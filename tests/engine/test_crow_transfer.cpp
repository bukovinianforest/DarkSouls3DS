#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <map>
#include <string>
#include <vector>
#include "engine/scene/scene.h"
#include "engine/anim/character.h"
#include "gameplay/cutscene/crow_transfer.h"
using namespace ds;
using namespace ds::gameplay;
namespace fs=std::filesystem;
namespace {
unsigned checks=0;
#define CHECK(x) do { ++checks; if(!(x)){std::fprintf(stderr,"%d: %s\n",__LINE__,#x);std::exit(1);} }while(0)
std::map<void*,size_t> buffers;size_t used=0,peak=0,calls=0,reject_at=SIZE_MAX;bool reject=false;
void* allocate(size_t n) {if(reject || ++calls>=reject_at)return nullptr;auto* p=std::malloc(n);if(p){buffers[p]=n;used+=n;peak=std::max(peak,used);}return p;}
void release(void* p) {if(p){CHECK(buffers.count(p));used-=buffers[p];buffers.erase(p);std::free(p);}}
struct Model {CharacterData data{};~Model(){freeCharacter(&data);}void load(fs::path p){CHECK(loadCharacter(p.c_str(),&data)==LoadError::None);}};
struct Recorder:AudioBackend {
    uint32_t voiceCount() const override{return 16;}
    bool upload(const SoundBankData&) override{return true;}
    void release() override{}
    bool start(uint32_t,uint32_t,float,float) override{return true;}
    void setGains(uint32_t,float,float) override{}
    void stop(uint32_t) override{}
    bool playing(uint32_t) const override{return false;}
};
}
int main(int argc,char** argv) {
    CHECK(argc==2);const fs::path assets=argv[1];
    const auto asylum=assets/"maps/m18_01_00_00", firelink=assets/"maps/m10_02_00_00";
    Model player,crow,crest;
    player.load(asylum/"chars/c0000/c0000.dsa");crow.load(asylum/"cinematics/c3510/c3510.dsa");
    crest.load(firelink/"chars/n6270/n6270.dsa");CHECK(crow.data.bone_count==235);
    CameraSystem cameras;CHECK(cameras.init());CrowTransfer scene(allocate,release);
    for(bool arrival:{false,true}) {
        const auto directory=arrival?firelink:asylum;
        SoundBankData bank{};CHECK(loadSoundBank((directory/"sounds.dsb").c_str(),&bank)==LoadError::None);
        Recorder recorder;AudioSystem audio;CHECK(audio.init(&recorder,&bank));
        CHECK(scene.start(directory.c_str(),arrival,&player.data,&crow.data,&crest.data,cameras));
        CHECK(scene.active());CHECK(scene.cut()==(arrival?110u:5u));
        CHECK(scene.residentBytes()<8u*1024u*1024u);const size_t allocations_before=calls;
        CHECK(std::fabs(scene.duration()-(arrival?24.333333f:39.0f))<.001f);
        CHECK(scene.pose(0).visible);CHECK(scene.pose(1).visible==arrival);
        const Vec3 start=scene.pose(0).root.position;
        CHECK(std::fabs(start.y-(arrival?28.181036f:211.67866f))<.002f);
        CHECK(std::fabs(start.z-(arrival?-182.25537f:88.82344f))<.002f);
        float elapsed=0;uint32_t seen=0,last=0;
        while(scene.active()) {
            if(scene.cut()!=last){++seen;last=scene.cut();}
            // Mixed frame schedule, exact source clock and bounded cut transitions.
            const float dt=checks%2 ? 1.f/20 : 1.f/30;
            CHECK(scene.update(dt,cameras,&audio));audio.update();elapsed+=dt;
            for(unsigned i=0;i<3;++i)if(scene.pose(i).visible) {
                CHECK(scene.pose(i).skin);CHECK(std::isfinite(scene.pose(i).root.position.y));
            }
            CHECK(elapsed<65);
        }
        CHECK(seen==(arrival?2u:3u));CHECK(scene.state()==CrowTransfer::State::Finished);
        std::printf("scene=%u elapsed=%.6f source=%.6f\n",scene.scene(),elapsed,scene.duration());std::fflush(stdout);
        CHECK(elapsed>=scene.duration()-.01f && elapsed<scene.duration()+.06f);
        CHECK(calls==allocations_before); // No file parsing/pose allocations at cut boundaries.
        std::printf("first journey audio scene=%u played=%u missing=%u\n",scene.scene(),audio.stats().played,audio.stats().missing);std::fflush(stdout);
        CHECK(audio.stats().played==(arrival?3u:27u));
        CHECK(audio.stats().missing==(arrival?1u:0u)); // Unresolved source TAE9/6259, reported, never substituted.
        audio.shutdown();freeSoundBank(&bank);
        scene.shutdown(cameras);CHECK(used==0);CHECK(!cameras.active());
        scene.shutdown(cameras);CHECK(used==0);
    }
    CHECK(scene.start(asylum.c_str(),false,&player.data,&crow.data,nullptr,cameras));
    scene.skip();CHECK(scene.state()==CrowTransfer::State::Finished);scene.shutdown(cameras);CHECK(used==0);
    CHECK(!scene.start("/nonexistent/crow",false,&player.data,&crow.data,nullptr,cameras));
    scene.shutdown(cameras);CHECK(used==0);
    reject=true;CHECK(!scene.start(asylum.c_str(),false,&player.data,&crow.data,nullptr,cameras));
    CHECK(std::strcmp(scene.error(),"source pose allocation failed")==0);
    scene.shutdown(cameras);CHECK(used==0);reject=false;
    reject_at=calls+3;CHECK(!scene.start(asylum.c_str(),false,&player.data,&crow.data,nullptr,cameras));
    CHECK(std::strcmp(scene.error(),"source pose allocation failed")==0);
    CHECK(scene.state()==CrowTransfer::State::Failed);CHECK(used==0);scene.shutdown(cameras);
    CHECK(!cameras.active());reject_at=SIZE_MAX;
    CHECK(!scene.start(firelink.c_str(),true,&player.data,&crow.data,nullptr,cameras));scene.shutdown(cameras);
    CHECK(scene.start(asylum.c_str(),false,&player.data,&crow.data,nullptr,cameras));
    CHECK(!scene.update(NAN,cameras,nullptr));CHECK(scene.time()==0);scene.shutdown(cameras);
    CHECK(used==0);CHECK(buffers.empty());CHECK(peak<14u*1024u*1024u);
    Model nest;nest.load(asylum/"cinematics/o8550/o8550.dsa");
    SceneData world;CHECK(loadScene((asylum/"scene.dsm").c_str(),&world)==LoadError::None);
    std::vector<DrawItem> map_draws(world.chunk_count);unsigned static_nest=0;
    for(uint32_t i=0;i<world.chunk_count;++i) {
        const auto& part=world.parts[world.chunks[i].part];
        if(part.entity_id==1811300) {CHECK(!std::strcmp(part.name,"o8550"));++static_nest;}
    }
    CHECK(static_nest>0);
    for(const uint32_t id:{100230u,180130u,180126u,100226u}) {
        const auto directory=id/10000==18?asylum:firelink;
        const float seconds=id==100230?22.666667f:id==180126?17.333334f:8.333334f;
        SoundBankData bank{};CHECK(loadSoundBank((directory/"sounds.dsb").c_str(),&bank)==LoadError::None);
        Recorder recorder;AudioSystem audio;CHECK(audio.init(&recorder,&bank));
        CHECK(scene.startScene(directory.c_str(),id,&player.data,&crow.data,&crest.data,cameras,&nest.data));
        CHECK(scene.scene()==id && scene.active());CHECK(std::fabs(scene.duration()-seconds)<.002f);
        CHECK(scene.pose(3).visible==(id==180130));
        for(uint32_t i=0;i<world.chunk_count;++i)map_draws[i].chunk=i;
        DrawList draws;draws.items=map_draws.data();draws.count=world.chunk_count;
        scene.filterWorldDraws(world,&draws);
        CHECK(draws.count==world.chunk_count-(id==180130?static_nest:0));
        const size_t before=calls;float elapsed=0;
        while(scene.active()) {
            const float dt=checks%3==0?1.f/20:checks%3==1?1.f/30:1.f/60;
            CHECK(scene.update(dt,cameras,&audio));audio.update();elapsed+=dt;CHECK(elapsed<seconds+.1f);
            for(unsigned i=0;i<4;++i)if(scene.pose(i).visible) {
                CHECK(scene.pose(i).skin && std::isfinite(scene.pose(i).root.position.y));
            }
        }
        CHECK(scene.state()==CrowTransfer::State::Finished && calls==before);
        std::printf("return scene=%u source=%.6f elapsed=%.6f resident=%zu played=%u missing=%u\n",
            id,scene.duration(),elapsed,scene.residentBytes(),audio.stats().played,audio.stats().missing);
        audio.shutdown();freeSoundBank(&bank);scene.shutdown(cameras);CHECK(used==0 && !cameras.active());
        for(uint32_t i=0;i<world.chunk_count;++i)map_draws[i].chunk=i;
        draws.count=world.chunk_count;scene.filterWorldDraws(world,&draws);CHECK(draws.count==world.chunk_count);
    }
    CHECK(!scene.startScene(asylum.c_str(),180130,&player.data,&crow.data,nullptr,cameras));
    scene.shutdown(cameras);CHECK(used==0);
    CHECK(!scene.startScene(asylum.c_str(),123456,&player.data,&crow.data,nullptr,cameras));
    scene.shutdown(cameras);CHECK(used==0);
    reject_at=calls+2;
    CHECK(!scene.startScene(asylum.c_str(),180130,&player.data,&crow.data,nullptr,cameras,&nest.data));
    scene.shutdown(cameras);CHECK(used==0 && !cameras.active());reject_at=SIZE_MAX;
    freeScene(&world);
    std::printf("crow transfer: %u checks, 0 failures; DCA allocation peak=%zu bytes\n",checks,peak);
}
