#include "visuals/projectile_proxy.h"
#include "visuals/surface_effects.h"
#include <filesystem>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <cmath>
#include <memory>
#include <map>
#include <vector>
extern "C" {u32 __ctru_linear_heap=0,__ctru_linear_heap_size=0;}
using namespace ds;using namespace ds::visuals;namespace fs=std::filesystem;
static void texture(const fs::path& dir,const char* name,unsigned size,int fmt=GPU_ETC1A4) {
    FILE* f=fopen((dir/name).c_str(),"wb");assert(f);unsigned v[]={size,size,unsigned(fmt)};assert(fwrite(v,sizeof(v),1,f)==1);fclose(f);
}
static void depth(const spy::State& s);
static void clean(){assert(spy::linear.empty()&&texture_mock::live.empty());}
static void water(const fs::path& dir) {
    // Minimal HOST-only surface fixture; no claim that Firelink contains water.
    struct Payload {WaterPatch patch;WaterVertex vertices[3];uint16_t indices[3];};
    Payload p{};p.patch.index_count=3;p.patch.max[0]=p.patch.max[2]=1;
    p.vertices[1].position[0]=1;p.vertices[2].position[2]=1;
    for(unsigned i=0;i<3;++i){p.vertices[i].normal[1]=1;p.indices[i]=i;std::memset(p.vertices[i].color,255,4);}
    constexpr unsigned bytes=sizeof(WaterPatch)+3*sizeof(WaterVertex)+6;
    WaterHeader h{dsf::fourcc('D','S','W','1'),1,sizeof(WaterHeader),sizeof(WaterHeader)+bytes,3,3,1,crc32(&p,bytes),0};
    FILE* f=fopen((dir/"water.dsw").c_str(),"wb");assert(f);assert(fwrite(&h,sizeof(h),1,f)==1&&fwrite(&p,bytes,1,f)==1);fclose(f);
}
// The largest file the converter writes is read, one vertex more is refused.
static void waterLimit(const fs::path& dir) {
    for(const uint32_t count:{kMaxWaterVertices,kMaxWaterVertices+1}) {
        std::vector<uint8_t> file(sizeof(WaterHeader)+sizeof(WaterPatch)+count*sizeof(WaterVertex)+6);
        auto& patch=*reinterpret_cast<WaterPatch*>(file.data()+sizeof(WaterHeader));patch.index_count=3;patch.max[0]=patch.max[2]=1;
        auto* v=reinterpret_cast<WaterVertex*>(&patch+1);
        for(uint32_t i=0;i<count;++i){v[i].normal[1]=1;v[i].position[0]=float(i&1);v[i].position[2]=float(i>>1&1);}
        const uint16_t last[3]={0,1,uint16_t(count-1)};std::memcpy(v+count,last,6);
        const uint32_t body=uint32_t(file.size()-sizeof(WaterHeader));
        *reinterpret_cast<WaterHeader*>(file.data())={dsf::fourcc('D','S','W','1'),1,sizeof(WaterHeader),uint32_t(file.size()),count,3,1,crc32(&patch,body),0};
        FILE* f=fopen((dir/"limit.dsw").c_str(),"wb");assert(f);assert(fwrite(file.data(),file.size(),1,f)==1);fclose(f);
        WaterData d;const LoadError error=loadWater((dir/"limit.dsw").c_str(),&d);
        assert(error==(count>kMaxWaterVertices?LoadError::BadSectionTable:LoadError::None));freeWater(&d);
    }
}
// Two kinds of effects: a torch every 10 m along -z and a small one a script can put out.
static void effects(const fs::path& dir) {
    struct Payload {EffectBook books[2];PlacedEffect placed[31];} p{};
    p.books[0]={530,1.f,2.f,-.5f,1.6f,1.f,16,4,4,64};p.books[1]={100,.2f,.2f,0,1.6f,.5f,16,4,4,32};
    for(unsigned i=0;i<30;++i)p.placed[i]={{0,0,-2-10.f*i},0,0,0,{1,0,0,0}};
    p.placed[30]={{1,0,-4},1,200,77,{0,0,0,0}};                              // a script's, at dummy 200 of object 77
    EffectsHeader h{{'D','F','X','1'},1,2,31,crc32(&p,sizeof(p)),0,0};
    const auto put=[&](const char* name){FILE* f=fopen((dir/name).c_str(),"wb");assert(f);assert(fwrite(&h,sizeof(h),1,f)==1&&fwrite(&p,sizeof(p),1,f)==1);fclose(f);};
    put("effects.dfx");texture(dir,"effect_0.t3x",256);texture(dir,"effect_1.t3x",128);
    EffectsData d;const auto refused=[&](auto change){auto was=p;change();h.crc=crc32(&p,sizeof(p));put("bad.dfx");p=was;return loadEffects((dir/"bad.dfx").c_str(),&d);};
    assert(refused([&]{p.placed[4].book=2;})==LoadError::BadReference && refused([&]{p.books[0].seconds=0;})==LoadError::BadReference);
    assert(refused([&]{p.books[1].frames=17;})==LoadError::BadReference && refused([&]{p.placed[9].position[1]=INFINITY;})==LoadError::BadReference);
    assert(refused([&]{p.placed[30].entity=0;})==LoadError::BadReference);
}
// Standing mist and small lights: what fills a whole field. `dir` gets the files of a map that has nothing else.
static FieldView lookingAhead(const Vec3& eye) {                              // along -z, 60 degrees high
    FieldView v;v.view=Mat4::identity();v.view.m[0][3]=-eye.x;v.view.m[1][3]=-eye.y;v.view.m[2][3]=-eye.z;
    v.eye=eye;v.focal=1/std::tan(.5236f);v.aspect=5/3.f;return v;
}
static VisParams seenFrom(const Vec3& eye) {
    VisParams vis{};vis.eye=eye;vis.draw_distance=32;vis.draw_groups[0]=1;vis.frustum.build(eye,0,0,1.0472f,5/3.f,.1f,60);return vis;
}
static void checkFields(const fs::path& dir) {
    fs::create_directories(dir);
    struct Payload {MistCard mist[40];LightField lights[2];} p{};
    for(unsigned i=0;i<40;++i)p.mist[i]={{float(i%5)*4-8,0,-3-1.f*i},8,4,.07f,{150,178,168},100,{0,0},0,{1,0,0,0}};
    p.lights[0]={{0,2,-8},{{4,0,0},{0,2,0},{0,0,4}},{.08f,.04f},3.33f,{.5f,1},{.05f,.2f},.5f,{.1f,.85f},{180,200,255,60},100,0,{0,0,0,0}};
    p.lights[1]=p.lights[0];p.lights[1].groups[0]=2;                          // another part of the map
    EffectsHeader h{{'D','F','X','1'},2,0,0,crc32(&p,sizeof(p)),40,2};
    const auto put=[&](const char* name){FILE* f=fopen((dir/name).c_str(),"wb");assert(f);assert(fwrite(&h,sizeof(h),1,f)==1&&fwrite(&p,sizeof(p),1,f)==1);fclose(f);};
    put("effects.dfx");texture(dir,"mist.t3x",64);texture(dir,"lights.t3x",32);
    EffectsData d;
    const auto refused=[&](auto change){auto was=p;auto before=h;change();h.crc=crc32(&p,sizeof(p));put("bad.dfx");p=was;h=before;return loadEffects((dir/"bad.dfx").c_str(),&d);};
    assert(refused([&]{h.version=1;})==LoadError::BadSectionTable && refused([&]{h.version=3;})==LoadError::BadVersion);
    assert(refused([&]{h.mist=kMaxMistCards+1;})==LoadError::BadSectionTable && refused([&]{h.books=1;})==LoadError::BadSectionTable);
    assert(refused([&]{h.mist=h.lights=0;})==LoadError::BadSectionTable && refused([&]{h.mist=41;})!=LoadError::None);
    assert(refused([&]{p.mist[3].width=NAN;})==LoadError::BadReference && refused([&]{p.mist[3].cover=0;})==LoadError::BadReference);
    assert(refused([&]{p.lights[1].count=kMaxFieldLights+1;})==LoadError::BadReference && refused([&]{p.lights[0].life=0;})==LoadError::BadReference);
    assert(refused([&]{p.lights[0].fade[1]=.05f;})==LoadError::BadReference && refused([&]{p.lights[0].axes[2][2]=INFINITY;})==LoadError::BadReference);
    assert(loadEffects((dir/"effects.dfx").c_str(),&d)==LoadError::None && d.mist_count==40 && d.light_count==2 && !d.book_count);
    // The share of the view is what the GPU fills: whole, half beside the edge, nothing behind.
    const Vec3 eye(0,1.6f,0);const FieldView v=lookingAhead(eye);
    const auto card=[&](float x,float y,float z,float w,float high){const Vec3 c[4]={{x-w,y,z},{x+w,y,z},{x+w,y+high,z},{x-w,y+high,z}};return screenShare(c,v);};
    const float tall=10*std::tan(.5236f);
    assert(std::fabs(card(0,1.6f-tall,-10,tall*5/3,2*tall)-1)<1e-4f && std::fabs(card(0,-50,-10,90,100)-1)<1e-4f);
    assert(std::fabs(card(tall*5/3,1.6f-tall,-10,tall*5/3,2*tall)-.5f)<1e-4f && card(0,0,5,3,3)==0);
    // However many banks stand before the eye, they never cover more than their share, and what is drawn is what was counted.
    ShownMist shown[kMaxShownMist];float most=0,screens=0;
    for(int i=0;i<4000;++i) {
        const Vec3 at((i%41)*.4f-8,1.6f+(i%7)*.3f,3-(i%97)*.45f);const VisParams vis=seenFrom(at);const FieldView from=lookingAhead(at);
        const uint32_t count=pickMist(d,vis,from,shown,&screens);float drawn=0;
        for(uint32_t k=0;k<count;++k)if(shown[k].seen>0){Vec3 c[4];mistCorners(d.mist[shown[k].card],at,c);drawn+=screenShare(c,from);}
        assert(std::fabs(drawn-screens)<1e-3f && screens<=kMistScreens);most=std::max(most,screens);
        for(uint32_t k=1;k<count;++k)assert(shown[k].distance<=shown[k-1].distance);
    }
    assert(most>kMistScreens*.8f);
    // One bank alone: whole at a distance, gone before the eye is in it, gone with the fog, and nowhere a step.
    EffectsData one=d;one.mist_count=1;MistCard lone=d.mist[0];lone.position[0]=0;lone.position[2]=0;lone.width=4;lone.height=2;one.mist=&lone;
    float before=-1;bool whole=false;
    for(float z=40;z>.2f;z-=.05f) {
        const Vec3 at(0,1.6f,z);VisParams vis=seenFrom(at);vis.draw_distance=60;
        FieldView from=lookingAhead(at);float fog[kFogLutEntries];
        for(int i=0;i<kFogLutEntries;++i)fog[i]=share((24-(from.zfar-(from.zfar-from.znear)*i/float(kFogLutEntries-1)))/8);
        from.visibility=fog;
        const float seen=pickMist(one,vis,from,shown,&screens) ? shown[0].seen : 0;
        if(before>=0)assert(std::fabs(seen-before)<.1f);
        if(z>25 || z<.8f)assert(seen==0);
        whole|=seen==1;before=seen;
    }
    assert(whole);
    // A bank grows out of the ground, ends where its picture does, stands along a slope and is no brighter than the fog.
    SurfaceVertex c[kMistVertices];lone.slope[0]=32;const Vec3 far_eye(0,1,20);
    mistCard(lone,0,3,far_eye,1,.2f,c);
    assert(std::fabs(c[0].position[0]+2)<1e-4f && std::fabs(c[0].position[1]+1)<1e-4f && std::fabs(c[1].position[1]-1)<1e-4f);
    for(const auto& x:c) {
        const float ground=x.position[0]*.5f,high=x.position[1]-ground,r=std::hypot(x.uv[0]-.5f,x.uv[1]-.5f);
        assert(high>-1e-4f && high<2.0001f && (high<1e-3f)==(x.color[3]==0));
        if(high>1e-3f)assert(x.color[3]==100 && .2126f*x.color[0]+.7152f*x.color[1]+.0722f*x.color[2]<=.2f*100+1 && x.color[1]>x.color[0]);
        if(high>1.999f)assert(r>=.5f);                                     // the picture holds nothing beyond this circle
    }
    mistCard(lone,0,3,far_eye,1,1,c);assert(c[2].color[1]==uint8_t(178*100/255.f+.5f));
    SurfaceVertex later[kMistVertices];mistCard(lone,0,4,far_eye,1,1,later);
    assert(std::fabs(std::hypot(later[8].uv[0]-c[8].uv[0],later[8].uv[1]-c[8].uv[1])-.07f*std::hypot(.5f,.5f))<2e-3f);   // turning only
    // Lights: born dark, dying dark, nowhere a jump, all in their box, the same for the same moment, never more than there is room for.
    const VisParams vis=seenFrom(eye);const auto light=std::make_unique<SurfaceVertex[]>(kMaxShownLights*kLightVertices);uint32_t looked=0;
    LightField still=d.lights[0];still.size[0]=.1f;still.size[1]=0;
    const auto at=[&](float t,uint32_t room=kMaxShownLights*kLightVertices){looked=0;return fieldLights(still,0,t,vis,v,room,&looked,light.get());};
    const uint32_t some=at(5);assert(some%3==0 && some>30*3 && some<100*3 && looked==100);
    const auto same=std::make_unique<SurfaceVertex[]>(some);std::copy(light.get(),light.get()+some,same.get());
    assert(at(5)==some && !std::memcmp(light.get(),same.get(),some*sizeof(SurfaceVertex)));
    for(uint32_t i=0;i<some;i+=3) {
        const auto& x=light[i];const Vec3 middle(x.position[0]+.05f,x.position[1]+.05f,x.position[2]);
        assert(std::fabs(middle.x)<5.3f && middle.y>-.1f && middle.y<5.3f && middle.z<-2.7f && middle.z>-13.3f);
        assert(x.color[2]<=255 && x.color[0]<=x.color[2] && x.uv[0]==0 && light[i+1].uv[0]==2 && light[i+2].uv[1]==2);
    }
    assert(at(5,30*3+2)==30*3);
    still.count=1;still.axes[0][0]=still.axes[1][1]=still.axes[2][2]=.01f;float was=-1;Vec3 stood;int lives=0;
    for(float t=0;t<20;t+=1/30.f) {
        const float lit=at(t) ? light[0].color[2]/255.f : 0;const Vec3 now(light[0].position[0],light[0].position[1],light[0].position[2]);
        if(was>=0)assert(std::fabs(lit-was)<.25f);
        if(lit>0 && was>0 && length(now-stood)>.02f){assert(lit<.25f && was<.25f);++lives;}   // only a dark light moves house
        if(lit==0 && was>0)++lives;
        was=lit;stood=now;
    }
    assert(lives>=3);
    assert(fieldLights(d.lights[1],1,5,vis,v,300,&looked,light.get())==0);    // its part of the map is not shown
    freeEffects(&d);
    // Drawn: one call each, the mist first, both blended as the flip books are; a paused clock draws the same picture again.
    MapEffects fx;assert(fx.init(dir.c_str()) && fx.ready() && fx.gpuBytes()<20000);
    RenderSettings settings;settings.fog=false;settings.fovy_deg=60;RenderStats stats;const float fog[3]={.3f,.3f,.3f};
    const auto first=spy::array_draws.size();
    assert(fx.draw(v.view,vis,settings,nullptr,fog,5,&stats,false)==0 && spy::array_draws.size()==first+2 && stats.draw_calls==2);
    assert(fx.mistShown()>0 && fx.mistScreens()<=kMistScreens && fx.lightsShown()>30 && spy::array_draws[first].count==int(fx.mistShown()*kMistVertices));
    const auto& s=spy::array_draws.back().state;assert(s.blend[2]==GPU_ONE && s.blend[3]==GPU_ONE_MINUS_SRC_ALPHA && s.env[0].func[0]==GPU_MODULATE);
    const auto flushes=spy::range_flushes;
    fx.draw(v.view,{},settings,nullptr,fog,6,&stats,true);assert(spy::array_draws.size()==first+4 && spy::range_flushes==flushes);
    fx.shutdown();assert(!fx.ready());
    fs::remove(dir/"mist.t3x");assert(fx.init(dir.c_str()));                  // no picture, no mist; the lights stay
    fx.draw(v.view,vis,settings,nullptr,fog,5,&stats,false);assert(fx.mistShown()==0 && fx.lightsShown()>30);fx.shutdown();
}
static void checkEffects(const fs::path& dir,SurfaceEffects& fx) {
    EffectsData d;assert(loadEffects((dir/"effects.dfx").c_str(),&d)==LoadError::None && d.book_count==2 && d.placed_count==31);
    VisParams vis{};vis.draw_distance=10000;vis.draw_groups[0]=1;ShownEffect shown[kMaxShownEffects];
    vis.frustum.build(Vec3(0,0,0),0,0,1,1.6f,.1f,1000);
    assert(pickEffects(d,nullptr,vis,shown)==kMaxShownEffects);                       // the nearest ones, the farthest first
    for(uint32_t i=1;i<kMaxShownEffects;++i)assert(shown[i].distance<=shown[i-1].distance);
    assert(shown[kMaxShownEffects-1].placed==0 && shown[kMaxShownEffects-2].placed==30 && shown[0].placed==22);
    const uint32_t out[8]={1u<<30};assert(pickEffects(d,out,vis,shown)==kMaxShownEffects && shown[kMaxShownEffects-2].placed==1);
    vis.draw_groups[0]=2;assert(pickEffects(d,nullptr,vis,shown)==1 && shown[0].placed==30);   // no draw groups: always there
    vis.draw_groups[0]=1;vis.draw_distance=15;assert(pickEffects(d,nullptr,vis,shown)==3);
    vis.frustum.build(Vec3(0,0,0),float(M_PI),0,1,1.6f,.1f,1000);assert(pickEffects(d,nullptr,vis,shown)==0);
    // A card keeps its size on the screen, stands before its point and fades one picture into the next.
    SurfaceVertex v[kEffectCardVertices];const Vec3 eye(0,0,0);
    effectCard(d.books[0],d.placed[1],0,.025f,eye,{1,0,0},1,v);                         // 12 m away, a quarter into frame 0
    const float near2=-v[0].position[2]/12;assert(near2>.96f && near2<.98f);
    assert(std::fabs((v[1].position[0]-v[0].position[0])/near2-1)<1e-4f && std::fabs((v[2].position[1]-v[1].position[1])/near2-2)<1e-4f);
    assert(std::fabs(v[0].position[1]/near2+.5f)<1e-4f && v[0].color[0]==191 && v[6].color[3]==64);
    assert(v[0].uv[0]<v[1].uv[0] && v[0].uv[1]<v[2].uv[1] && std::fabs(v[6].uv[0]-v[0].uv[0]-.25f)<1e-5f && v[2].uv[1]<1 && v[0].uv[1]>.75f);
    // It gives way to an eye that comes close, measured to the card and not to its foot: smoke in front of the camera hides nobody.
    const auto& torch=d.placed[1];const Vec3 foot(torch.position[0],torch.position[1],torch.position[2]);   // 1 m wide, 2 m high
    assert(effectNear(d.books[0],torch,eye)==1 && effectNear(d.books[0],torch,foot)==0 && effectNear(d.books[0],torch,foot+Vec3(1.61f,1,0))==1);
    assert(std::fabs(effectNear(d.books[0],torch,foot+Vec3(.96f,1.4f,0))-.5f)<1e-4f && std::fabs(effectNear(d.books[0],torch,foot+Vec3(0,2.46f,0))-.5f)<1e-4f);
    // Cards that fill the view share a fixed number of views; the one that no longer fits is weakened, those behind it are gone.
    EffectBook mist=d.books[0];mist.width=20;mist.height=40;EffectFill fill;
    assert(fill.take(d.books[0],12,.96f,5/3.f)==1 && fill.left>kEffectScreens-.01f);
    assert(fill.take(mist,5,.96f,5/3.f)==1);const float last=fill.take(mist,6,.96f,5/3.f);assert(last>.2f && last<.3f);
    assert(fill.take(mist,7,.96f,5/3.f)==0 && fill.take(d.books[0],12,.96f,5/3.f)==0);
    assert(fill.take(0)==0);                                                             // what is out of view, when nothing is left
    // A cloud of spray whose middle is out of the view covers what is measured of it, not a whole view.
    EffectBook spray=mist;spray.width=13.3f;spray.height=9.3f;spray.bottom=-1.8f;PlacedEffect beside=torch;beside.position[0]=9;beside.position[1]=0;beside.position[2]=-4;
    Vec3 edge[4];effectCorners(spray,beside,eye,{1,0,0},edge);FieldView ahead;ahead.view=Mat4::identity();ahead.eye=eye;ahead.focal=2*.96f;
    const float part=screenShare(edge,ahead);assert(spray.width>kWideEffect && part>.05f && part<.5f);
    EffectFill whole;whole.take(spray,4,.96f,5/3.f);assert(whole.left<=.2501f);
    effectCard(d.books[1],d.placed[30],3,.8f,eye,{0,0,0},.5f,v);for(const auto& x:v)assert(isFinite(x.position[0]) && x.color[0]<=64);
    freeEffects(&d);
    // Drawn: one call per kind, colour multiplied already, no GPU fog (the cards are faded), nothing without the file.
    RenderSettings settings;settings.fog=true;settings.fog_near=5;settings.fog_far=40;settings.fog_depth=FogDepthMode::Linear;float color[]={.1f,.2f,.3f};C3D_Tex dummy;RenderStats stats;
    vis.draw_distance=100;vis.frustum.build(Vec3(0,0,0),0,0,1,1.6f,.1f,1000);
    fx.drawEffects(nullptr,Mat4::identity(),vis,settings,nullptr,color,&dummy,&stats);assert(fx.frameInfo().effects_shown==4);
    stats={};fx.effects().put(30,false);                                                // dark until its script lights it
    const auto view=Mat4::identity();const auto first=spy::array_draws.size();fx.advance(0);
    fx.drawEffects(nullptr,view,vis,settings,nullptr,color,&dummy,&stats);
    assert(spy::array_draws.size()==first+2 && stats.draw_calls==2 && fx.frameInfo().effects_shown==5);   // 2, 4, 12, 22 and 32 m; fog is complete at 40
    const auto& s=spy::array_draws.back().state;depth(s);
    assert(s.blend[2]==GPU_ONE && s.blend[3]==GPU_ONE_MINUS_SRC_ALPHA && s.fog_mode==GPU_NO_FOG && s.env[0].func[0]==GPU_MODULATE);
    const auto drawn=spy::array_draws.size();const auto flushes=spy::range_flushes;
    fx.setReplay(true);fx.drawEffects(nullptr,view,{},settings,nullptr,color,&dummy,&stats);fx.setReplay(false);
    assert(spy::array_draws.size()==drawn+2 && spy::range_flushes==flushes);
    fx.effects().put(30,true);fx.advance(0);fx.drawEffects(nullptr,view,vis,settings,nullptr,color,&dummy,&stats);assert(spy::array_draws.size()==drawn+3);
    fx.effects().put(30,false);
    fx.effects().move(30,{1,0,4});fx.drawEffects(nullptr,view,vis,settings,nullptr,color,&dummy,&stats);assert(fx.frameInfo().effects_shown==4);   // behind the eye
    fx.effects().move(30,{1,0,-4});fx.drawEffects(nullptr,view,vis,settings,nullptr,color,&dummy,&stats);assert(fx.frameInfo().effects_shown==5);
    // Two clouds beside the view: the flame in its middle keeps its light, which two whole views would have taken.
    fs::create_directories(dir/"spray");fs::copy_file(dir/"effect_0.t3x",dir/"spray"/"effect_0.t3x",fs::copy_options::overwrite_existing);
    fs::copy_file(dir/"effect_1.t3x",dir/"spray"/"effect_1.t3x",fs::copy_options::overwrite_existing);
    struct Payload {EffectBook books[2];PlacedEffect placed[3];} p{};assert(loadEffects((dir/"effects.dfx").c_str(),&d)==LoadError::None);
    p.books[0]=d.books[0];p.books[1]=d.books[1];p.books[1].width=13.3f;p.books[1].height=9.3f;p.books[1].bottom=-1.8f;freeEffects(&d);
    p.placed[0]={{0,-1,-12},0,0,0,{0,0,0,0}};p.placed[1]={{9,0,-4},1,0,0,{0,0,0,0}};p.placed[2]={{-9,0,-4},1,0,0,{0,0,0,0}};
    EffectsHeader h{{'D','F','X','1'},1,2,3,crc32(&p,sizeof(p)),0,0};FILE* f=fopen((dir/"spray"/"effects.dfx").c_str(),"wb");
    assert(f && fwrite(&h,sizeof(h),1,f)==1 && fwrite(&p,sizeof(p),1,f)==1);fclose(f);
    MapEffects wide;assert(wide.init((dir/"spray").c_str()));settings.fog=false;settings.fovy_deg=55;
    const auto before=spy::array_draws.size();assert(wide.draw(view,vis,settings,nullptr,color,.1f,nullptr,false)==3 && spy::array_draws.size()==before+2);
    wide.shutdown();
}
// The effects of attacks: one call per kind of effect, brightest in the open, gone in full fog and behind the eye.
static void strikes(const fs::path& dir) {
    struct Payload {StrikeBook books[2];StrikeBullet bullet;} p{};
    for(int i=0;i<2;++i)p.books[i]={uint32_t(100+i),2,2,-1,1,1,16,4,4,32,uint8_t(i?kStrikeLoop:0),{}};
    p.bullet={500,1,0,1};
    StrikesHeader h{{'D','F','A','1'},1,2,1,crc32(&p,sizeof(p))};FILE* f=fopen((dir/"strikes.dfa").c_str(),"wb");
    assert(f && fwrite(&h,sizeof(h),1,f)==1 && fwrite(&p,sizeof(p),1,f)==1);fclose(f);
    StrikeVisuals cards;assert(!cards.init(dir.c_str()));                                    // no pictures yet
    texture(dir,"strike_0.t3x",128);texture(dir,"strike_1.t3x",128);assert(cards.init(dir.c_str()) && cards.data()->book_count==2);
    StrikePool pool;pool.bind(cards.data()->books,2);
    const float at[4][3]={{0,0,-8},{1,0,-6},{0,0,-9},{0,0,9}};
    assert(pool.spawn(0,at[0],1,0) && pool.spawn(1,at[1],1,7) && pool.spawn(1,at[2],1,8) && pool.spawn(0,at[3],1,0));
    pool.update(.1f);
    VisParams vis{};vis.draw_distance=40;vis.frustum.build(Vec3(0,0,0),0,0,1,1.6f,.1f,1000);
    RenderSettings settings;settings.fovy_deg=55;RenderStats stats;const auto view=Mat4::identity();
    const auto first=spy::array_draws.size();
    assert(cards.draw(pool,view,vis,settings,nullptr,&stats,false)==3 && spy::array_draws.size()==first+2 && stats.draw_calls==2);
    const auto flushes=spy::range_flushes;
    assert(cards.draw(pool,view,{},settings,nullptr,&stats,true)==3 && spy::range_flushes==flushes);   // the other eye
    pool.update(2);assert(cards.draw(pool,view,vis,settings,nullptr,nullptr,false)==2);           // the blow is over, the two flames burn on
    pool.clear();assert(cards.draw(pool,view,vis,settings,nullptr,nullptr,false)==0);
    cards.shutdown();assert(!cards.ready() && !cards.gpuBytes());
}
static void depth(const spy::State& s){assert(s.depth&&s.depth_function==GPU_GREATER&&s.depth_write==GPU_WRITE_COLOR&&s.cull==GPU_CULL_NONE&&!s.alpha);}
int main(int argc,char** argv) {
    spy::model_texenv_flush=true;
    assert(argc==3);const fs::path bundle=argv[1],dir=argv[2];fs::create_directories(dir);
    for(const char* f:{"fog_gates.fgx","bombs.bfx"})fs::copy_file(bundle/"maps/m18_01_00_00"/f,dir/f,fs::copy_options::overwrite_existing);
    // The sewers' streams, the lower Burg's puddle, the lake under the great tree; Blighttown's swamp is painted ground.
    // Oolacile has the most water of all maps; a bundle may still hold it from before the water step.
    for(const char* map:{"m10_00_00_00","m10_03_00_00","m13_02_00_00","m12_01_00_00"}) {
        if(!std::strncmp(map,"m12_01",6) && !fs::exists(bundle/"maps"/map/"water.dsw"))continue;
        WaterData source;assert(loadWater((bundle/"maps"/map/"water.dsw").c_str(),&source)==LoadError::None);
        printf("%s: %u patches of water, %u vertices\n",map,unsigned(source.header->patches),unsigned(source.header->vertices));freeWater(&source);
    }
    water(dir);waterLimit(dir);effects(dir);strikes(dir);
    texture(dir,"fog_20032.t3x",128);texture(dir,"fog_20035.t3x",256);
    texture(dir,"treasure_1036.t3x",128);texture(dir,"bonfire_flame.t3x",256);texture(dir,"water_normal.t3x",128);
    for(unsigned id:{991,801,1046,20016,20031,1055,20030,50153}){char name[32];snprintf(name,sizeof(name),"bomb_%u.t3x",id);texture(dir,name,128);}
    TreasureFrame frame;frame.count=2;frame.points[0].position={0,1,-3};frame.points[1]={{2,1,-3},0,0,true};
    SurfaceVertex v[12];assert(treasureVertices(frame,.1f,{1,0,0},{0,1,0},v,12)==12);
    assert(v[0].color[3]==255&&v[0].color[0]==128&&v[6].color[1]==255);
    assert(std::fabs(v[1].position[0]-v[0].position[0]-.46875f)<1e-6);
    assert(std::fabs(v[7].position[0]-v[6].position[0]-1.5f)<1e-6);
    assert(treasureVertices(frame,0,{1,0,0},{0,1,0},v,6)==6&&v[0].color[3]==192);
    assert(treasureVertices(frame,NAN,{1,0,0},{0,1,0},v,12)==0);
    CoatingFrame coating;SurfaceVertex cv[CoatingFrame::kCapacity*6];
    Mat34 weapon{};weapon.m[0][0]=weapon.m[1][1]=weapon.m[2][2]=1;weapon.m[0][3]=2;
    for(uint32_t goods:{310u,311u}) {
        gameplay::PlayerEffects::Coating effect{goods,202000,59.95f,0,false};
        coating=coatingPresentation(effect,weapon);assert(coating.count==4 && coating.goods==goods);
        const auto* anchors=weapon_fx_source::anchors(202000);
        assert(coating.points[0].x==2+anchors->points[0][0]);
        assert(coatingVertices(coating,{1,0,0},{0,1,0},cv,24)==24);
        assert(std::fabs(cv[1].position[0]-cv[0].position[0]-.625f)<1e-6);
        assert(cv[0].color[0]==255 && cv[0].color[1]==(goods==310?128:188));
        assert(cv[0].color[3]>=126 && cv[0].color[3]<=128);
        coating.age=1;assert(coatingVertices(coating,{1,0,0},{0,1,0},cv,7)==6 && cv[0].color[3]==255);
        coating.age=NAN;assert(coatingVertices(coating,{1,0,0},{0,1,0},cv,24)==0);
    }
    coating=coatingPresentation({311,202000,59,0,false},weapon);
    {
        // A stream is one soft disc for each of its bullets in the colour of its source effect; the cloud after a blast is two.
        gameplay::ProjectilePool::Shot mist;SurfaceVertex mv[4*kProxyDiscVertices];const auto eye=Mat4::identity();
        mist.active=true;mist.spec.interval=.2f;mist.spec.radius=.3f;mist.spec.radius_max=.7f;mist.spec.radius_spread=.6f;
        mist.spec.lifetime=.6f;mist.spec.colour=0xBFA577;mist.position={0,1,-2};mist.time=.3f;
        assert(projectileGlows(mist) && projectileProxy(mist,eye,mv,4*kProxyDiscVertices)==kProxyDiscVertices);
        assert(mv[0].color[0]==0xBF && mv[0].color[1]==0xA5 && mv[0].color[2]==0x77 && mv[0].color[3]>0 && mv[1].color[3]==0);
        const auto young=mv[0].color[3];mist.position.z=-3;mist.time=.5f;
        assert(projectileProxy(mist,eye,mv,kProxyDiscVertices)==kProxyDiscVertices && mv[0].position[2]==-3 && mv[0].color[3]<young);
        assert(projectileProxy(mist,eye,mv,kProxyDiscVertices-1)==kProxyDiscVertices/2 && projectileProxy(mist,eye,mv,8)==0);
        mist.spec.interval=0;mist.detonated=mist.lingering=true;mist.spec.linger_radius=2.8f;mist.spec.linger_life=4;mist.time=1;mist.position={0,1,-5};
        assert(projectileProxy(mist,eye,mv,4*kProxyDiscVertices)==2*kProxyDiscVertices && mv[0].color[1]==0xA5);
        mist.time=4;assert(projectileProxy(mist,eye,mv,4*kProxyDiscVertices)==2*kProxyDiscVertices && mv[0].color[3]==0);
    }
    SurfaceEffects fx;assert(fx.init(dir.c_str(),true,true,true)&&fx.treasuresReady()&&fx.waterReady()&&fx.flameReady());
    const auto view=Mat4::identity();RenderSettings settings;settings.fog=false;VisParams vis{};vis.draw_distance=10000;
    float color[]={.1f,.2f,.3f};float sh[3][4]{};C3D_Tex dummy;RenderStats stats;
    fx.drawGates(FogGateFrame{2,{{1811991,true},{1811701,true}}},view,settings,nullptr,color,&dummy,&stats);
    assert(!spy::array_draws.empty());depth(spy::array_draws.back().state);assert(spy::array_draws.back().state.blend[3]==GPU_ONE_MINUS_SRC_ALPHA);
    fx.advance(5);fx.drawGates(FogGateFrame{2,{{1811991,true},{1811701,true}}},view,settings,nullptr,color,&dummy,&stats);
    fx.drawTreasures(frame,view,settings,nullptr,color,&dummy,&stats);
    auto s=spy::array_draws.back().state;depth(s);assert(s.blend[3]==GPU_ONE&&s.env[0].func[1]==GPU_MODULATE);
    assert(s.uniform[spy::location("uvScale")][0]==.79f);
    const auto core_draws=spy::array_draws.size();const auto core_vertices=stats.vertices;
    fx.drawTreasures(frame,view,settings,nullptr,color,&dummy,&stats,coating);
    assert(spy::array_draws.size()==core_draws+1 && spy::array_draws.back().count==36);
    assert(stats.vertices-core_vertices==36);depth(spy::array_draws.back().state);
    assert(spy::array_draws.back().state.blend[3]==GPU_ONE);
    for(float x:s.uniform[spy::location("flow")])assert(x==0);
    for(unsigned i=1;i<6;++i)assert(s.env[i].func[0]==GPU_REPLACE&&s.env[i].func[1]==GPU_REPLACE);
    checkEffects(dir,fx);checkFields(dir/"fields");
    dsl::FlameRecord flame{};flame.height=2;flame.width=1;flame.columns=flame.rows=8;flame.cycle_seconds=1;
    const auto previous=spy::array_draws.size();fx.drawBonfires(&flame,1,1,view,vis,settings,nullptr,color,&dummy,&stats);
    assert(spy::array_draws.size()==previous+1);
    depth(spy::array_draws.back().state);assert(spy::array_draws.back().state.blend[3]==GPU_ONE);
    gameplay::ProjectilePool pool;Mat34 hand{};hand.m[0][0]=hand.m[1][1]=hand.m[2][2]=1;
    BombFxData source;assert(loadBombFx((dir/"bombs.bfx").c_str(),&source)==LoadError::None);
    const auto bomb_start=spy::array_draws.size();
    const float held=(source.header->held_start+source.header->held_end)*.5f;
    fx.drawBombs(pool,view,settings,nullptr,color,&dummy,&hand,0,held,&stats);
    freeBombFx(&source);assert(spy::array_draws.size()>bomb_start);
    depth(spy::array_draws.back().state);assert(spy::array_draws.back().state.blend[3]==GPU_ONE_MINUS_SRC_ALPHA);
    fx.drawWater(view,vis,settings,nullptr,color,sh,&dummy,&stats);assert(!spy::draws.empty());
    depth(spy::draws.back());assert(spy::draws.back().blend[3]==GPU_ONE_MINUS_SRC_ALPHA);
    // Water is lit when it comes into view and again only after the eye moved; out of reach it is neither lit nor drawn.
    assert(fx.frameInfo().water_lit==1);
    {
        auto water_draws=[&](const VisParams& at){fx.advance(0);const auto n=spy::draws.size();
            fx.drawWater(view,at,settings,nullptr,color,sh,&dummy,&stats);return spy::draws.size()-n;};
        VisParams at=vis;
        assert(water_draws(at)==1 && fx.frameInfo().water_lit==0);
        at.eye.y+=5;assert(water_draws(at)==1 && fx.frameInfo().water_lit==1);
        at.eye.y+=.05f;assert(water_draws(at)==1 && fx.frameInfo().water_lit==0);
        at.eye.x=1.5f+at.draw_distance;assert(water_draws(at)==0 && fx.frameInfo().water_lit==0);
        at=vis;at.frustum.build(Vec3(.5f,1,.5f),0,1.2f,.8f,1.6f,.1f,60);assert(water_draws(at)==0);   // looking up
        assert(water_draws(vis)==1);
    }
    fx.drawGates(FogGateFrame{1,{{1811991,true}}},view,settings,nullptr,color,&dummy,&stats);s=spy::array_draws.back().state;
    depth(s);assert(s.blend[3]==GPU_ONE_MINUS_SRC_ALPHA);for(unsigned i=1;i<6;++i)assert(s.env[i].func[0]==GPU_REPLACE);
    // Stereo's second eye (setReplay): the first eye's draws again, from the vertices it built, with
    // other inputs ignored and no linear memory written or flushed while the GPU may still read it.
    // Shadows and projectile proxies (empty pool here) are not covered. Calls/memory only.
    struct EyeDraws {std::vector<spy::ArrayDraw> arrays;std::vector<spy::State> elements;};
    auto draw_eye=[&](bool replay){
        const size_t a=spy::array_draws.size(),e=spy::draws.size();
        const TreasureFrame none;fx.setReplay(replay);
        fx.drawGates(replay ? FogGateFrame{} : FogGateFrame{2,{{1811991,true},{1811701,true}}},view,settings,nullptr,color,&dummy,&stats);
        fx.drawTreasures(replay ? none : frame,view,settings,nullptr,color,&dummy,&stats,replay ? CoatingFrame{} : coating);
        fx.drawBonfires(&flame,1,replay ? 0 : 1,view,vis,settings,nullptr,color,&dummy,&stats);
        fx.drawBombs(pool,view,settings,nullptr,color,&dummy,replay ? nullptr : &hand,0,held,&stats);
        fx.drawWater(view,vis,settings,nullptr,color,sh,&dummy,&stats);
        fx.setReplay(false);
        return EyeDraws{{spy::array_draws.begin()+a,spy::array_draws.end()},{spy::draws.begin()+e,spy::draws.end()}};
    };
    auto same_state=[](const spy::State& a,const spy::State& b){
        return !std::memcmp(a.env,b.env,sizeof(a.env)) && !std::memcmp(a.uniform,b.uniform,sizeof(a.uniform)) &&
               !std::memcmp(a.blend,b.blend,sizeof(a.blend)) && a.depth==b.depth && a.depth_write==b.depth_write &&
               a.alpha==b.alpha && a.cull==b.cull && a.fog_mode==b.fog_mode && a.fog_color==b.fog_color;};
    fx.advance(.25f);const unsigned eye_flushes=spy::range_flushes;
    const auto left=draw_eye(false);assert(spy::range_flushes>eye_flushes && left.arrays.size()>=4 && !left.elements.empty());
    std::map<void*,std::vector<uint8_t>> linear;
    for(const auto& [p,n]:spy::linear)linear[p].assign(static_cast<uint8_t*>(p),static_cast<uint8_t*>(p)+n);
    const unsigned left_flushes=spy::range_flushes;
    const auto right=draw_eye(true);
    assert(spy::range_flushes==left_flushes);
    for(const auto& [p,n]:spy::linear)assert(!std::memcmp(p,linear.at(p).data(),n));
    assert(right.arrays.size()==left.arrays.size() && right.elements.size()==left.elements.size());
    for(size_t i=0;i<left.arrays.size();++i)
        assert(right.arrays[i].first==left.arrays[i].first && right.arrays[i].count==left.arrays[i].count &&
               same_state(right.arrays[i].state,left.arrays[i].state));
    for(size_t i=0;i<left.elements.size();++i)assert(same_state(right.elements[i],left.elements[i]));
    // The next frame builds from its own inputs again; a replay right after advance has nothing to repeat.
    fx.advance(.25f);const auto next=draw_eye(false);assert(spy::range_flushes>left_flushes && next.arrays.size()==left.arrays.size());
    fx.advance(.25f);const auto stale=draw_eye(true);assert(stale.arrays.empty());
    fx.shutdown();clean();
    TreasureVisuals t;for(unsigned i=0;i<3;++i){assert(t.init(dir.c_str())&&t.gpuBytes()==16384+(TreasureFrame::kCapacity+CoatingFrame::kCapacity+TreasureFrame::kMaxSigns*TreasureFrame::kSignStrokes)*6*sizeof(SurfaceVertex));t.shutdown();clean();}
    texture_mock::fail_at=texture_mock::calls+1;assert(!t.init(dir.c_str()));t.shutdown();clean();texture_mock::fail_at=0;
    spy::linear_fail_at=spy::linear_calls+1;assert(!t.init(dir.c_str()));clean();spy::linear_fail_at=0;
    texture(dir,"treasure_1036.t3x",64);assert(!t.init(dir.c_str()));clean();
    fs::remove(dir/"treasure_1036.t3x");assert(fx.init(dir.c_str(),false,false,false)&&!fx.treasuresReady());fx.shutdown();clean();
    texture(dir,"treasure_1036.t3x",128);
    assert(fx.init(dir.c_str(),false,false,false)&&fx.treasuresReady());fx.shutdown();clean();
    fs::remove(dir/"fog_20035.t3x");assert(!fx.init(dir.c_str(),false,true,true)&&!fx.ready());fx.shutdown();clean();
    puts("PASS production surface owners: original core vertices, additive vs source-over, depth/no-depth-write, six-stage TEV reset across fog/treasure/bonfire/bombs/water, stereo second-eye replay without linear writes, repeated lifecycle and missing/corrupt texture fallback; GPU spy only");
}
