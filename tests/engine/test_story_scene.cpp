// StoryScene (gameplay/cutscene/story_scene.h) on a small made-up scene: what it shows and what it refuses.
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <functional>
#include <vector>
#include "engine/core/crc32.h"
#include "gameplay/cutscene/story_scene.h"

using namespace ds;
using Story=gameplay::StoryScene;

namespace {
int failures=0;
#define CHECK(x) do{if(!(x)){std::printf("%s:%d CHECK %s\n",__FILE__,__LINE__,#x);++failures;}}while(0)
constexpr uint32_t kScene=990001,kFlame=0x80000041u;
bool near(float a,float b) { return std::fabs(a-b)<2e-3f; }

// Two bones, the second a metre along the first.
struct Model {
    dsf::CharBone bones[2]{};
    CharacterData data;
    Model() {
        for(int b=0;b<2;++b) {
            bones[b].parent=int16_t(b-1);bones[b].track=-1;bones[b].local_q[3]=1;bones[b].local_t[0]=float(b);
            for(int i=0;i<3;++i)bones[b].inv_bind[i*5]=1;
            bones[b].inv_bind[3]=-float(b);
            std::snprintf(bones[b].name,sizeof(bones[b].name),"Bone%d",b);
        }
        data.bones=bones;data.bone_count=2;
    }
};
constexpr uint16_t kStill=Story::kStill;
void copy(char* to,const char* from,size_t n) { std::strncpy(to,from,n); }
// Cut 0: a walker (scale of three parts on its second bone), a mark, a piece that moves and an object whose second bone moves.
// Cut 1: the walker and a piece of another map; the scenery of cut 1 is that map's.
struct File {
    Story::Header head{{'D','S','T','1'},2,2,3,4,3,0,kScene,0,0,0};
    Story::Cut cuts[2]{{10,2,0,2,0,3,0,2,0,0,{1,0,0,0}},{20,1,2,1,3,1,2,1,Story::kElsewhere,1500,{2,0,0,0}}};
    Story::Actor actors[3]{};
    Story::Prop props[3]{};
    Story::Cue cues[4]{};
    Story::Bone wbones[2]{};
    Story::Root wroots[3]{};        // the walker: one a second
    uint8_t wrows[3][32]{};         // the second bone: place, scale of three, turn
    Story::Root mark[2]{};
    Story::Root piece[2]{};
    Story::Bone obones[2]{};
    Story::Root oroots[2]{};
    uint8_t orows[2][24]{};         // place, stretch along the bone, turn
    Story::Root far[1]{};
    char text[8]="Hello";
    explicit File(const Model& m) {
        wbones[0]={{0,0,0,1},{0,0,0},{1,1,1},kStill,kStill,kStill,0};
        wbones[1]={{0,0,0,1},{1,0,0},{1,1,1},24,0,12,1};
        obones[0]={{0,0,0,1},{0,0,0},{1,1,1},kStill,kStill,kStill,0};
        obones[1]={{0,0,0,1},{1,0,0},{1,1,1},16,0,12,0};
        for(int i=0;i<3;++i) {
            wroots[i]={{float(i)*2,0,0},{0,0,0,32767}};
            const float t[3]={1+float(i),0,0},sc[3]={1+float(i),2+float(i),3+float(i)};const int16_t q[4]={0,0,0,int16_t(i==1?-32767:32767)};   // the same turn
            std::memcpy(wrows[i],t,12);std::memcpy(wrows[i]+12,sc,12);std::memcpy(wrows[i]+24,q,8);
        }
        for(int i=0;i<2;++i) {
            oroots[i]={{0,float(i)*4,0},{0,0,0,32767}};
            const float t[3]={1,float(i),0},sc=2+float(i);const int16_t q[4]={0,0,0,32767};
            std::memcpy(orows[i],t,12);std::memcpy(orows[i]+12,&sc,4);std::memcpy(orows[i]+16,q,8);
        }
        mark[0]={{0,5,0},{0,0,0,32767}};mark[1]={{0,7,0},{0,0,0,32767}};
        piece[0]={{10,0,0},{0,0,0,32767}};piece[1]={{20,0,0},{0,0,0,32767}};
        far[0]={{7,8,9},{0,0,0,32767}};
        const uint32_t check=Story::skeletonCheck(m.data);
        // The data, piece by piece (bytes() writes them in this order); the tables point into it.
        const uint32_t walker=0,marks=walker+sizeof(wbones)+sizeof(wroots)+sizeof(wrows),pieces=marks+sizeof(mark),
                       object=pieces+sizeof(piece),farther=object+sizeof(obones)+sizeof(oroots)+sizeof(orows);
        actors[0]={"c9990",check,2,3,1,32,walker};
        actors[1]={"",0,0,2,1,0,marks};
        actors[2]={"c9990",check,2,1,1,32,walker};
        auto name=[](Story::Prop& p,const char* part,const char* model,int32_t entity,uint16_t map,Story::PropKind kind) {
            copy(p.name,part,15);copy(p.model,model,7);p.entity=entity;p.map=map;p.kind=uint16_t(kind);
        };
        name(props[0],"m2510B1","",-1,1001,Story::PropKind::Piece);props[0].frames=2;props[0].rate=1;props[0].offset=pieces;
        name(props[1],"o1303_0000","o9990",1011111,1001,Story::PropKind::Object);
        props[1].skeleton=check;props[1].bones=2;props[1].frames=2;props[1].rate=1;props[1].stride=24;props[1].offset=object;
        name(props[2],"o5100_0000","",-1,1500,Story::PropKind::Object);props[2].frames=1;props[2].rate=1;props[2].offset=farther;
        cues[0]={uint16_t(Story::Kind::FadeIn),0,0,0,0,.5f,0};
        cues[1]={uint16_t(Story::Kind::Effect),0,kFlame,41,.5f,1.5f,1};
        cues[2]={uint16_t(Story::Kind::Text),0,0,1,1,2,0};
        cues[3]={uint16_t(Story::Kind::FadeOut),0,0,0,.25f,.75f,0};
    }
    std::vector<uint8_t> bytes() {
        std::vector<uint8_t> body;
        const auto put=[&](const void* p,size_t n){const auto* b=static_cast<const uint8_t*>(p);body.insert(body.end(),b,b+n);};
        put(cuts,sizeof(cuts));put(actors,sizeof(actors));put(props,sizeof(props));put(cues,sizeof(cues));
        std::vector<uint8_t> data;
        const auto into=[&](const void* p,size_t n){const auto* b=static_cast<const uint8_t*>(p);data.insert(data.end(),b,b+n);};
        into(wbones,sizeof(wbones));into(wroots,sizeof(wroots));into(wrows,sizeof(wrows));into(mark,sizeof(mark));into(piece,sizeof(piece));
        into(obones,sizeof(obones));into(oroots,sizeof(oroots));into(orows,sizeof(orows));into(far,sizeof(far));
        head.data_bytes=uint32_t(data.size());head.text_bytes=sizeof(text);
        put(data.data(),data.size());put(text,sizeof(text));
        head.crc=crc32(body.data(),body.size());
        std::vector<uint8_t> all(sizeof(head));std::memcpy(all.data(),&head,sizeof(head));
        all.insert(all.end(),body.begin(),body.end());return all;
    }
};

void shows() {
    const Model m;File f(m);const auto bytes=f.bytes();Story s;
    CHECK(s.loadData(bytes.data(),bytes.size(),kScene) && s.cutCount()==2 && s.modelCount()==2 && !std::strcmp(s.modelName(0),"c9990") &&
          !std::strcmp(s.modelName(1),"o9990"));
    CHECK(!s.ready() && !s.sample(0,0) && !s.prop(0,0,0));
    CHECK(s.bind(0,&m.data) && !s.ready() && s.bind(1,&m.data) && s.ready() && !s.bind(2,&m.data));
    // Halfway between two rows: the walk, the second bone's place, and its stretch on its own skin alone.
    CHECK(s.sample(0,.5f) && s.people()==1);
    const auto& one=s.person(0);
    CHECK(one.model==&m.data && near(one.root.position.x,1) && near(one.root.rotation[3],1));
    CHECK(near(one.skin[0].m[0][0],1) && near(one.skin[0].m[0][3],0));
    CHECK(near(one.skin[1].m[0][0],1.5f) && near(one.skin[1].m[1][1],2.5f) && near(one.skin[1].m[2][2],3.5f) && near(one.skin[1].m[0][3],0));  // all three parts
    // Past its last row a part stands; a cut may have fewer people.
    CHECK(s.sample(0,50) && near(s.person(0).root.position.x,4));
    CHECK(s.sample(1,.5f) && s.people()==1 && near(s.person(0).root.position.x,0));
    CHECK(!s.sample(2,0) && !s.people());
    // Props: the pieces and objects that move, per cut.
    CHECK(s.propCount(0)==2 && s.propCount(1)==1 && !s.propCount(2));
    const auto* piece=s.prop(0,0,.5f);
    CHECK(piece && !std::strcmp(piece->name,"m2510B1") && piece->entity==-1 && piece->map==1001 && piece->kind==Story::PropKind::Piece &&
          !piece->skin && !piece->model && near(piece->root.position.x,15) && near(piece->root.rotation[3],1));
    const auto* bell=s.prop(0,1,.5f);
    CHECK(bell && !std::strcmp(bell->name,"o1303_0000") && bell->entity==1011111 && bell->model==&m.data && bell->skin && near(bell->root.position.y,2));
    CHECK(bell && near(bell->skin[1].m[0][0],2.5f) && near(bell->skin[1].m[1][1],1) && near(bell->skin[1].m[1][3],.5f) && near(bell->skin[0].m[0][3],0));
    CHECK(!s.prop(0,2,0) && !s.prop(2,0,0) && !s.prop(0,0,NAN));
    const auto* far=s.prop(1,0,9);
    CHECK(far && !std::strcmp(far->name,"o5100_0000") && far->map==1500 && near(far->root.position.z,9));
    // The skins of the props do not overwrite the people's, and the roots alone cost no skins.
    CHECK(s.sample(0,.5f) && near(s.person(0).skin[1].m[0][0],1.5f) && s.prop(0,1,.5f,false)->skin);
    uint32_t where=0;
    CHECK(!s.elsewhere(0) && s.elsewhere(1,&where) && where==1500 && !s.elsewhere(2) && s.cut(1).flags==Story::kElsewhere);
    Vec3 at(0,0,0);
    CHECK(!s.effect(0,.4f,kFlame,&at) && s.effect(0,.5f,kFlame,&at) && near(at.y,6) && !s.effect(0,1,kFlame+1,&at) &&
          !s.effect(0,1.5f,kFlame,&at) && !s.effect(1,.5f,kFlame,&at));
    CHECK(near(s.darkness(0,0),1) && near(s.darkness(0,.25f),.5f) && near(s.darkness(0,1),0));
    CHECK(near(s.darkness(1,0),0) && near(s.darkness(1,.5f),.5f) && near(s.darkness(1,1),1));      // and stays
    CHECK(!s.line(0,.9f) && s.line(0,1) && !std::strcmp(s.line(0,1),"Hello") && !s.line(1,.5f));
    s.shutdown();CHECK(!s.loaded() && !s.cutCount() && !s.sample(0,0) && !s.line(0,1) && !s.propCount(0) && !s.elsewhere(1));
}
void refuses() {
    const Model m;Story s;
    const auto bad=[&](const char* what,const std::function<void(File&)>& change) {
        File f(m);change(f);const auto bytes=f.bytes();
        if(s.loadData(bytes.data(),bytes.size(),kScene) || s.loaded()){std::printf("accepted: %s\n",what);++failures;}
    };
    bad("another version",[](File& f){f.head.version=3;});
    bad("a turn of more than a circle",[](File& f){f.head.turn=360;});
    bad("too many cuts",[](File& f){f.head.cuts=Story::kMaxCuts+1;});
    bad("an unknown cut flag",[](File& f){f.cuts[0].flags=2;});
    bad("elsewhere on no map",[](File& f){f.cuts[1].map=0;});
    bad("a map on a cut that is here",[](File& f){f.cuts[0].map=1001;});
    bad("elsewhere on a map past the grid",[](File& f){f.cuts[1].map=10000;});
    bad("a cut past the props",[](File& f){f.cuts[1].props=2;});
    bad("a nameless prop",[](File& f){f.props[0].name[0]=0;});
    bad("an open prop name",[](File& f){std::memset(f.props[0].name,'o',16);});
    bad("a prop of no kind",[](File& f){f.props[0].kind=2;});
    bad("a prop of no map",[](File& f){f.props[0].map=0;});
    bad("a prop entity below -1",[](File& f){f.props[0].entity=-2;});
    bad("a prop without rows",[](File& f){f.props[0].frames=0;});
    bad("a prop past the data",[](File& f){f.props[0].offset=1u<<30;});
    bad("an odd prop offset",[](File& f){f.props[0].offset+=2;});
    bad("a prop rate that is no number",[](File& f){f.props[0].rate=NAN;});
    bad("a prop with bones and no model",[](File& f){f.props[1].model[0]=0;});
    bad("a prop with a model and no bones",[](File& f){std::memcpy(f.props[0].model,"c9990",6);});
    bad("a bone scale row past its stride",[](File& f){f.wbones[1].grows=24;});
    bad("a bone that is wide by 2",[](File& f){f.wbones[1].wide=2;});
    bad("another scene",[](File& f){f.head.scene=1;});
    bad("no cuts",[](File& f){f.head.cuts=0;});
    bad("too many parts",[](File& f){f.head.actors=60000;});
    bad("no duration",[](File& f){f.cuts[0].duration=0;});
    bad("a duration that is no number",[](File& f){f.cuts[0].duration=NAN;});
    bad("cuts out of order",[](File& f){f.cuts[1].id=10;});
    bad("a cut past the parts",[](File& f){f.cuts[1].actors=2;});
    bad("a cut past the cues",[](File& f){f.cuts[1].cues=9;});
    bad("no rows",[](File& f){f.actors[0].frames=0;});
    bad("rows past the data",[](File& f){f.actors[0].frames=900;});
    bad("an offset past the data",[](File& f){f.actors[1].offset=1u<<30;});
    bad("an odd offset",[](File& f){f.actors[1].offset=2;});
    bad("a rate that is no number",[](File& f){f.actors[0].rate=INFINITY;});
    bad("a model without bones",[](File& f){f.actors[0].bones=0;});
    bad("an open model name",[](File& f){std::memset(f.actors[0].model,'c',8);});
    bad("a bone past its row",[](File& f){f.wbones[1].turns=28;});
    bad("an effect on no mark",[](File& f){f.cues[1].link=3;});
    bad("a line past the texts",[](File& f){f.cues[2].link=8;});
    bad("an open line",[](File& f){f.text[7]='x';});
    bad("a cue that ends before it starts",[](File& f){f.cues[1].end=0;});
    bad("an unknown cue",[](File& f){f.cues[0].kind=4;});
    File f(m);auto bytes=f.bytes();
    for(size_t n=0;n<bytes.size();++n)CHECK(!s.loadData(bytes.data(),n,kScene));             // cut short anywhere
    // Any damaged byte is refused, but for where the scene stands: any place and any turn are valid ones.
    const auto place=[](size_t i){const size_t o=offsetof(Story::Header,origin),t=offsetof(Story::Header,turn);return (i>=o && i<o+12) || i==t;};
    for(size_t i=0;i<bytes.size();++i)if(!place(i)){bytes[i]^=0x10;CHECK(!s.loadData(bytes.data(),bytes.size(),kScene));bytes[i]^=0x10;}
    CHECK(!s.load("/nonexistent/scene.dst",kScene) && !s.loaded());
    // A model converted anew with other bones is not the one the scene was made for.
    Model other;other.bones[1].name[4]='9';
    CHECK(s.loadData(bytes.data(),bytes.size(),kScene) && !s.bind(0,&other.data) && !s.ready() && !s.bind(0,nullptr) && s.bind(0,&m.data));
    CHECK(!s.bind(1,&other.data) && !s.ready() && s.bind(1,&m.data) && s.ready());      // a prop's model is checked the same way
    // A file of version 1 (its 28-byte header) is refused, and says why.
    {
        std::vector<uint8_t> old(bytes.begin(),bytes.end());const uint16_t one=1;std::memcpy(old.data()+4,&one,2);
        CHECK(!s.loadData(old.data(),old.size(),kScene) && std::strstr(s.error(),"version"));
        const uint8_t tiny[12]={'D','S','T','1',1,0};
        CHECK(!s.loadData(tiny,sizeof(tiny),kScene) && std::strstr(s.error(),"version"));
    }
    // No memory: refused, nothing kept.
    Story poor([](size_t)->void*{return nullptr;},[](void*){});
    CHECK(!poor.loadData(bytes.data(),bytes.size(),kScene) && !poor.loaded());
}
// A made-up file of `cuts` cuts with `props` root-only props each, `people` people and `marks` marks in the first: the limits.
std::vector<uint8_t> sized(uint32_t cuts,uint32_t props,uint32_t marks) {
    std::vector<Story::Cut> c(cuts);std::vector<Story::Actor> a(marks?marks:0);std::vector<Story::Prop> p(size_t(cuts)*props);
    Story::Root root{{0,0,0},{0,0,0,32767}};
    for(uint32_t i=0;i<cuts;++i)c[i]={10+i,1,0,uint16_t(i?0:marks),0,0,uint16_t(i*props),uint16_t(props),0,0,{0,0,0,0}};
    for(auto& x:a){x={"",0,0,1,1,0,0};}
    for(auto& x:p){std::strcpy(x.name,"o1000");x.entity=-1;x.map=1001;x.frames=1;x.rate=1;}
    std::vector<uint8_t> body;
    const auto put=[&](const void* v,size_t n){const auto* b=static_cast<const uint8_t*>(v);body.insert(body.end(),b,b+n);};
    put(c.data(),c.size()*sizeof(Story::Cut));put(a.data(),a.size()*sizeof(Story::Actor));put(p.data(),p.size()*sizeof(Story::Prop));put(&root,sizeof(root));
    Story::Header h{{'D','S','T','1'},2,uint16_t(cuts),uint16_t(a.size()),0,uint16_t(p.size()),0,kScene,sizeof(root),0,crc32(body.data(),body.size())};
    std::vector<uint8_t> all(sizeof(h));std::memcpy(all.data(),&h,sizeof(h));all.insert(all.end(),body.begin(),body.end());return all;
}
void limits() {
    Story s;
    // Exactly what the limits allow is read; one more is refused.
    auto f=sized(Story::kMaxCuts,Story::kMaxProps,Story::kMaxMarks);
    CHECK(s.loadData(f.data(),f.size(),kScene) && s.cutCount()==Story::kMaxCuts && s.propCount(1)==Story::kMaxProps);
    f=sized(Story::kMaxCuts+1,1,0);CHECK(!s.loadData(f.data(),f.size(),kScene));
    f=sized(1,Story::kMaxProps+1,0);CHECK(!s.loadData(f.data(),f.size(),kScene));
    f=sized(1,0,Story::kMaxMarks+1);CHECK(!s.loadData(f.data(),f.size(),kScene));
    // The limits the scenes of the list need (the real maxima of the converter's report are in the header's comment).
    static_assert(Story::kMaxActors>=12 && Story::kMaxMarks>=16 && Story::kMaxProps>=36 && Story::kMaxBones>=512 && Story::kMaxModels>=8,"limits");
    std::vector<uint8_t> big(Story::kMaxBytes+1,0);
    CHECK(!s.loadData(big.data(),big.size(),kScene) && !s.loaded());
}
} // namespace

int main() {
    shows();refuses();limits();
    std::printf("story scene: %s\n",failures?"FAILED":"ok");
    return failures?1:0;
}
