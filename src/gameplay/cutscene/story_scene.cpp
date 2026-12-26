#include "story_scene.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include "engine/core/crc32.h"
#include "engine/core/finite.h"

namespace ds::gameplay {
static_assert(sizeof(StoryScene::Header)==44 && sizeof(StoryScene::Cut)==40 && sizeof(StoryScene::Actor)==28 &&
              sizeof(StoryScene::Prop)==52 && sizeof(StoryScene::Cue)==24 && sizeof(StoryScene::Bone)==48 && sizeof(StoryScene::Root)==20,"DST1 layout");
namespace {
constexpr float kShort=1.f/32767.f;
void between(const float a[4],const float b[4],float w,float out[4]) {
    const float side=a[0]*b[0]+a[1]*b[1]+a[2]*b[2]+a[3]*b[3]<0?-1.f:1.f;
    float n=0;
    for(int i=0;i<4;++i){out[i]=a[i]*(1-w)+b[i]*w*side;n+=out[i]*out[i];}
    n=n>1e-12f?1.f/std::sqrt(n):0;
    for(int i=0;i<4;++i)out[i]*=n;
}
void turn(const uint8_t* at,float q[4]) {
    int16_t s[4];std::memcpy(s,at,sizeof(s));
    for(int i=0;i<4;++i)q[i]=float(s[i])*kShort;
}
}
bool StoryScene::fail(const char* why) { shutdown();error_=why;return false; }
void StoryScene::shutdown() {
    if(bytes_)release_(bytes_);
    if(skins_)release_(skins_);
    bytes_=nullptr;skins_=prop_skins_=world_=nullptr;size_=skin_bytes_=0;head_={};model_count_=people_=0;
    for(auto& m:bound_)m=nullptr;
    for(auto& p:shown_)p={};
    error_="none";
}
uint32_t StoryScene::skeletonCheck(const CharacterData& model) {
    uint32_t crc=0;
    for(uint32_t b=0;b<model.bone_count;++b) {
        uint8_t row[26];
        std::memcpy(row,model.bones[b].name,24);std::memcpy(row+24,&model.bones[b].parent,2);
        crc=crc32(row,sizeof(row),crc);
    }
    return crc;
}
bool StoryScene::load(const char* path,uint32_t scene) {
    shutdown();
    FILE* f=path?std::fopen(path,"rb"):nullptr;
    if(!f)return fail("scene file missing");
    std::fseek(f,0,SEEK_END);const long size=std::ftell(f);std::rewind(f);
    if(size<8 || size_t(size)>kMaxBytes){std::fclose(f);return fail("scene file size");}
    bytes_=static_cast<uint8_t*>(allocate_(size_t(size)));size_=size_t(size);
    const bool read=bytes_ && std::fread(bytes_,1,size_,f)==size_;
    std::fclose(f);
    if(!bytes_)return fail("no memory for the scene");
    return read?parse(scene):fail("scene file unread");
}
bool StoryScene::loadData(const uint8_t* bytes,size_t size,uint32_t scene) {
    shutdown();
    if(!bytes || size<8 || size>kMaxBytes)return fail("scene file size");
    bytes_=static_cast<uint8_t*>(allocate_(size));size_=size;
    if(!bytes_)return fail("no memory for the scene");
    std::memcpy(bytes_,bytes,size);return parse(scene);
}
bool StoryScene::track(uint16_t bones,uint16_t frames,float rate,uint32_t stride,uint32_t offset,const char* model) {
    const Header& h=head_;
    const size_t need=size_t(bones)*sizeof(Bone)+size_t(frames)*(sizeof(Root)+stride);
    if(!frames || bones>kMaxBones || !(rate>0) || !isFinite(rate) || offset%4 || stride%4 || stride>kMaxBones*36 || model[7] ||
       offset>h.data_bytes || need>h.data_bytes-offset || !model[0]!=!bones)return false;
    const auto* rows=reinterpret_cast<const Bone*>(data_+offset);
    const auto inside=[&](uint16_t at,uint32_t size){return at==kStill || (at%4==0 && at+size<=stride);};
    for(uint32_t b=0;b<bones;++b)
        if(rows[b].wide>1 || !inside(rows[b].turns,8) || !inside(rows[b].moves,12) || !inside(rows[b].grows,rows[b].wide?12:4))return false;
    if(bones) {
        uint32_t m=0;while(m<model_count_ && std::strcmp(models_[m],model))++m;
        if(m==model_count_) {
            if(m==kMaxModels)return false;
            std::memcpy(models_[model_count_++],model,8);
        }
    }
    return true;
}
bool StoryScene::parse(uint32_t scene) {
    char magic[4];uint16_t version=0;
    std::memcpy(magic,bytes_,4);std::memcpy(&version,bytes_+4,2);
    if(!std::memcmp(magic,"DST1",4) && version!=kVersion)return fail("scene file of another version: convert the scene again");
    if(size_<sizeof(Header))return fail("scene file size");
    std::memcpy(&head_,bytes_,sizeof(head_));
    const Header& h=head_;
    if(!isFinite(h.origin[0]) || !isFinite(h.origin[1]) || !isFinite(h.origin[2]))return fail("scene origin");
    const size_t tables=sizeof(Header)+size_t(h.cuts)*sizeof(Cut)+size_t(h.actors)*sizeof(Actor)+size_t(h.props)*sizeof(Prop)+size_t(h.cues)*sizeof(Cue);
    if(std::memcmp(h.magic,"DST1",4) || h.version!=kVersion || h.turn>=360 || h.scene!=scene || !h.cuts || h.cuts>kMaxCuts || h.data_bytes>size_ ||
       h.text_bytes>size_ || tables>size_ || tables+h.data_bytes+h.text_bytes!=size_ || crc32(bytes_+sizeof(h),size_-sizeof(h))!=h.crc)
        return fail("not this scene's file");
    cuts_=reinterpret_cast<const Cut*>(bytes_+sizeof(h));
    actors_=reinterpret_cast<const Actor*>(cuts_+h.cuts);
    props_=reinterpret_cast<const Prop*>(actors_+h.actors);
    cues_=reinterpret_cast<const Cue*>(props_+h.props);
    data_=reinterpret_cast<const uint8_t*>(cues_+h.cues);
    texts_=reinterpret_cast<const char*>(data_+h.data_bytes);
    if(h.text_bytes && texts_[h.text_bytes-1])return fail("an open line");
    for(uint32_t i=0;i<h.actors;++i) {
        const Actor& a=actors_[i];
        if(!track(a.bones,a.frames,a.rate,a.stride,a.offset,a.model))return fail("a broken part");
    }
    for(uint32_t i=0;i<h.props;++i) {
        const Prop& p=props_[i];
        if(!p.name[0] || p.name[15] || p.kind>uint16_t(PropKind::Piece) || p.entity<-1 || !p.map || p.map>9999 ||
           !track(p.bones,p.frames,p.rate,p.stride,p.offset,p.model))return fail("a broken prop");
    }
    uint32_t most=0,most_props=0,most_bones=0;
    for(uint32_t c=0;c<h.cuts;++c) {
        const Cut& cut=cuts_[c];uint32_t people=0,marks=0,bones=0,prop_bones=0;
        if(!(cut.duration>0) || !isFinite(cut.duration) || (c && cut.id<=cuts_[c-1].id) || uint32_t(cut.first_actor)+cut.actors>h.actors ||
           uint32_t(cut.first_cue)+cut.cues>h.cues || uint32_t(cut.first_prop)+cut.props>h.props || cut.props>kMaxProps ||
           (cut.flags&~kElsewhere) || ((cut.flags&kElsewhere)?(!cut.map || cut.map>9999):cut.map!=0))
            return fail("a broken cut");
        for(uint32_t a=0;a<cut.actors;++a){const Actor& one=actors_[cut.first_actor+a];if(one.bones){++people;bones+=one.bones;most_bones=std::max<uint32_t>(most_bones,one.bones);}else ++marks;}
        for(uint32_t a=0;a<cut.props;++a){const Prop& one=props_[cut.first_prop+a];prop_bones+=one.bones;most_bones=std::max<uint32_t>(most_bones,one.bones);}
        if(people>kMaxActors || marks>kMaxMarks)return fail("a crowded cut");
        most=std::max(most,bones);most_props=std::max(most_props,prop_bones);
    }
    for(uint32_t i=0;i<h.cues;++i) {
        const Cue& q=cues_[i];
        if(q.kind>uint16_t(Kind::Text) || !isFinite(q.start) || !isFinite(q.end) || q.end<q.start ||
           (q.kind==uint16_t(Kind::Effect) && q.link>=h.actors) || (q.kind==uint16_t(Kind::Text) && q.link>=h.text_bytes))return fail("a broken cue");
    }
    if(most || most_props) {
        skin_bytes_=(size_t(most)+most_props+most_bones)*sizeof(Mat34);skins_=static_cast<Mat34*>(allocate_(skin_bytes_));
        if(!skins_)return fail("no memory for the poses");
        prop_skins_=skins_+most;world_=prop_skins_+most_props;
    }
    return true;
}
bool StoryScene::bind(uint32_t i,const CharacterData* model) {
    if(i>=model_count_ || !model || !model->bones || model->bone_count>kMaxBones)return false;
    const uint32_t check=skeletonCheck(*model);
    for(uint32_t a=0;a<head_.actors;++a)
        if(actors_[a].bones && !std::strcmp(actors_[a].model,models_[i]) && (actors_[a].bones!=model->bone_count || actors_[a].skeleton!=check)) {
            error_="the model is not the one the scene was made for";return false;
        }
    for(uint32_t a=0;a<head_.props;++a)
        if(props_[a].bones && !std::strcmp(props_[a].model,models_[i]) && (props_[a].bones!=model->bone_count || props_[a].skeleton!=check)) {
            error_="the model is not the one the scene was made for";return false;
        }
    bound_[i]=model;return true;
}
bool StoryScene::ready() const {
    if(!bytes_)return false;
    for(uint32_t i=0;i<model_count_;++i)if(!bound_[i])return false;
    return true;
}
void StoryScene::root(uint16_t bones,uint16_t frames,uint32_t offset,float row,CharTransform* out) const {
    const auto* rows=reinterpret_cast<const Root*>(data_+offset+size_t(bones)*sizeof(Bone));
    const uint32_t lo=uint32_t(row),hi=std::min<uint32_t>(lo+1,frames-1);const float w=row-float(lo);
    float p[4],n[4];turn(reinterpret_cast<const uint8_t*>(rows[lo].q),p);turn(reinterpret_cast<const uint8_t*>(rows[hi].q),n);
    between(p,n,w,out->rotation);
    const auto mix=[&](int k){return rows[lo].t[k]+(rows[hi].t[k]-rows[lo].t[k])*w;};
    out->position=Vec3(mix(0),mix(1),mix(2));out->scale=1;
}
const CharacterData* StoryScene::bound(const char* name) const {
    for(uint32_t m=0;m<model_count_;++m)if(!std::strcmp(models_[m],name))return bound_[m];
    return nullptr;
}
// The bones of one part at a row: places, turns and scales between two rows, into `skin`. `world_` is the scratch.
void StoryScene::posed(uint16_t count,uint16_t frames,uint32_t stride,uint32_t offset,float row,const CharacterData* model,Mat34* skin) {
    const auto* bones=reinterpret_cast<const Bone*>(data_+offset);
    const uint8_t* rows=data_+offset+size_t(count)*sizeof(Bone)+size_t(frames)*sizeof(Root);
    const uint32_t lo=uint32_t(row),hi=std::min<uint32_t>(lo+1,frames-1);const float w=row-float(lo);
    const uint8_t* before=rows+size_t(lo)*stride;const uint8_t* after=rows+size_t(hi)*stride;
    for(uint32_t b=0;b<count;++b) {
        const Bone& bone=bones[b];float q[4],t[3],scale[3];
        std::memcpy(q,bone.q,sizeof(q));std::memcpy(t,bone.t,sizeof(t));std::memcpy(scale,bone.scale,sizeof(scale));
        if(bone.turns!=kStill){float x[4],y[4];turn(before+bone.turns,x);turn(after+bone.turns,y);between(x,y,w,q);}
        if(bone.moves!=kStill) {
            float x[3],y[3];std::memcpy(x,before+bone.moves,12);std::memcpy(y,after+bone.moves,12);
            for(int k=0;k<3;++k)t[k]=x[k]+(y[k]-x[k])*w;
        }
        if(bone.grows!=kStill) {
            float x[3]={scale[0],scale[1],scale[2]},y[3]={scale[0],scale[1],scale[2]};
            std::memcpy(x,before+bone.grows,bone.wide?12:4);std::memcpy(y,after+bone.grows,bone.wide?12:4);
            for(int k=0;k<(bone.wide?3:1);++k)scale[k]=x[k]+(y[k]-x[k])*w;
        }
        const Mat34 local=mat34FromTq(t,q);const int parent=model->bones[b].parent;
        world_[b]=parent>=0 && uint32_t(parent)<b?mul34(world_[parent],local):local;
        Mat34 scaled=world_[b],bind;
        for(int r=0;r<3;++r)for(int c=0;c<3;++c)scaled.m[r][c]*=scale[c];      // across the bone, and only what hangs on it
        std::memcpy(bind.m,model->bones[b].inv_bind,sizeof(bind.m));
        skin[b]=mul34(scaled,bind);
    }
}
bool StoryScene::sample(uint32_t index,float time,bool skins) {
    people_=0;
    if(!ready() || index>=head_.cuts || !isFinite(time))return false;
    const Cut& cut=cuts_[index];Mat34* skin=skins_;
    for(uint32_t i=0;i<cut.actors;++i) {
        const Actor& a=actors_[cut.first_actor+i];
        if(!a.bones)continue;
        const float row=std::max(0.f,std::min(time*a.rate,float(a.frames-1)));
        Person& p=shown_[people_++];p.model=bound(a.model);p.skin=skin;root(a.bones,a.frames,a.offset,row,&p.root);
        if(skins)posed(a.bones,a.frames,a.stride,a.offset,row,p.model,skin);
        skin+=a.bones;
    }
    return true;
}
bool StoryScene::elsewhere(uint32_t index,uint32_t* map) const {
    if(index>=cutCount() || !(cuts_[index].flags&kElsewhere))return false;
    if(map)*map=cuts_[index].map;
    return true;
}
const StoryScene::PropShown* StoryScene::prop(uint32_t index,uint32_t i,float time,bool skins) {
    if(!ready() || index>=head_.cuts || i>=cuts_[index].props || !isFinite(time))return nullptr;
    const Cut& cut=cuts_[index];Mat34* skin=prop_skins_;
    for(uint32_t k=0;k<i;++k)skin+=props_[cut.first_prop+k].bones;
    const Prop& p=props_[cut.first_prop+i];
    const float row=std::max(0.f,std::min(time*p.rate,float(p.frames-1)));
    PropShown& out=props_shown_[i];
    out.name=p.name;out.entity=p.entity;out.map=p.map;out.kind=PropKind(p.kind);out.model=p.bones?bound(p.model):nullptr;out.skin=nullptr;
    root(p.bones,p.frames,p.offset,row,&out.root);
    if(p.bones){out.skin=skin;if(skins)posed(p.bones,p.frames,p.stride,p.offset,row,out.model,skin);}
    return &out;
}
bool StoryScene::effect(uint32_t index,float time,uint32_t key,Vec3* at) const {
    if(index>=cutCount())return false;
    const Cut& cut=cuts_[index];
    for(uint32_t i=0;i<cut.cues;++i) {
        const Cue& q=cues_[cut.first_cue+i];
        if(q.kind!=uint16_t(Kind::Effect) || q.key!=key || time<q.start || time>=q.end)continue;
        const Actor& a=actors_[q.link];CharTransform t;
        root(a.bones,a.frames,a.offset,std::max(0.f,std::min(time*a.rate,float(a.frames-1))),&t);
        if(at)*at=t.position;
        return true;
    }
    return false;
}
float StoryScene::darkness(uint32_t index,float time) const {
    if(index>=cutCount())return 0;
    const Cut& cut=cuts_[index];float dark=0;
    for(uint32_t i=0;i<cut.cues;++i) {
        const Cue& q=cues_[cut.first_cue+i];
        const float w=q.end>q.start?std::max(0.f,std::min((time-q.start)/(q.end-q.start),1.f)):time>=q.start?1.f:0.f;
        if(q.kind==uint16_t(Kind::FadeIn))dark=std::max(dark,1-w);
        if(q.kind==uint16_t(Kind::FadeOut))dark=std::max(dark,w);       // and stays: nothing lights the scene again
    }
    return dark;
}
const char* StoryScene::line(uint32_t index,float time) const {
    if(index>=cutCount())return nullptr;
    const Cut& cut=cuts_[index];
    for(uint32_t i=0;i<cut.cues;++i) {
        const Cue& q=cues_[cut.first_cue+i];
        if(q.kind==uint16_t(Kind::Text) && time>=q.start && time<q.end && texts_[q.link])return texts_+q.link;
    }
    return nullptr;
}
} // namespace ds::gameplay
