#include "app/app_lifecycle.h"
#include "runtime/map_lifecycle.h"
#include "runtime/save_shutdown.h"
#include <cstdio>
#include <cstdlib>
#include <vector>
#include <algorithm>

static unsigned checks=0;
#define CHECK(x) do { ++checks; if (!(x)) { std::fprintf(stderr,"%s:%d: %s\n",__FILE__,__LINE__,#x); std::abort(); } } while(0)
struct AppResources {
    std::vector<int> calls;
    void waitForGpu(){calls.push_back(1);}
    void closeUi(){calls.push_back(2);}
    void closeRenderer(){calls.push_back(3);}
    void closeLog(){calls.push_back(4);}
    void closeRomfs(){calls.push_back(5);}
    void closePlatform(){calls.push_back(6);}
};
struct MapResources {
    std::vector<int> calls;
    bool gpu_pending=false, music_worker=false, ambience_worker=false, audio_live=false;
    bool palettes=false, actors=false, lua=false, light=false, diagnostics=false;
    bool scene=false, reader_pending=false, collision=false, queries=false;
    void waitForGpu(){calls.push_back(1);gpu_pending=false;}
    void releaseSurfaces(){CHECK(!gpu_pending);calls.push_back(2);}
    void closeMusic(){calls.push_back(3);music_worker=false;}
    void closeAmbience(){CHECK(!music_worker);calls.push_back(4);ambience_worker=false;}
    void closeSound(){CHECK(!ambience_worker);calls.push_back(5);audio_live=false;}
    void releaseCinematics(){CHECK(!gpu_pending);calls.push_back(6);palettes=false;}
    void releaseActors(){CHECK(!palettes);calls.push_back(7);actors=lua=false;}
    void releaseLighting(){CHECK(!actors && !gpu_pending);calls.push_back(8);light=false;}
    void releaseFrameDiagnostics(){calls.push_back(9);diagnostics=false;}
    void closeScene(){CHECK(!gpu_pending);calls.push_back(10);reader_pending=false;scene=false;}
    void stopReader(){CHECK(!reader_pending && !scene);calls.push_back(11);}
    void detachSpatial(){calls.push_back(12);queries=false;}
    void releaseCollision(){CHECK(!queries);calls.push_back(13);collision=false;}
    void unbindRenderer(){CHECK(!actors && !scene && !audio_live && !collision);calls.push_back(14);}
};
static void appLifecycle() {
    for(unsigned fail=0;fail<4;++fail) {
        ds::app::AppLifecycle life;AppResources r;
        if(fail>0)life.acquiredPlatform();
        if(fail>1)life.acquiredRomfs(true);
        if(fail>2)life.acquiredRenderer();
        life.shutdown(r);
        const std::vector<int> expected=fail==0?std::vector<int>{}:fail==1?std::vector<int>{2,3,4,6}:
            fail==2?std::vector<int>{2,3,4,5,6}:std::vector<int>{1,2,3,4,5,6};
        CHECK(r.calls==expected);CHECK(!life.platform() && !life.renderer() && !life.romfs());
        life.shutdown(r);CHECK(r.calls==expected);
        life.acquiredPlatform();life.acquiredRenderer();life.shutdown(r);
        CHECK(!life.platform());
    }
}
static void maps() {
    ds::runtime::MapLifecycle life;
    for(unsigned acquired=0;acquired<13;++acquired) {
        MapResources r;
        CHECK(life.begin());CHECK(!life.begin());CHECK(life.owned());
        r.collision=acquired>0;r.queries=acquired>1;r.scene=acquired>2;
        r.reader_pending=acquired>3;r.actors=acquired>4;r.lua=acquired>4;
        r.palettes=acquired>5;r.gpu_pending=acquired>6;r.audio_live=acquired>7;
        r.ambience_worker=acquired>8;r.music_worker=acquired>9;r.light=acquired>10;r.diagnostics=acquired>11;
        if(acquired%2==0) { life.quiesce(r);life.quiesce(r);CHECK(r.calls==std::vector<int>({1,2})); }
        life.shutdown(r);
        CHECK(r.calls==std::vector<int>({1,2,3,4,5,6,7,8,9,10,11,12,13,14}));
        CHECK(!life.owned() && !r.lua && !r.actors && !r.reader_pending && !r.collision);
        life.shutdown(r);CHECK(r.calls.size()==14);
    }
}
static void saveFailureHandling() {
    struct Worker {
        bool join_ok=false, stored=false;unsigned stops=0,seals=0;
        bool seal(int,uint32_t){++seals;return true;}
        bool stop(uint64_t){++stops;return join_ok;}
        bool finalStored()const{return stored;}
    };
    for(bool enabled:{false,true})for(bool joined:{false,true})for(bool stored:{false,true}) {
        Worker worker;worker.join_ok=joined;worker.stored=stored;unsigned pumps=0;
        const auto result=ds::runtime::finishSave(enabled,worker,42,7,[&]{++pumps;return true;},3);
        CHECK(worker.stops==(joined?1u:3u) && result.joined==joined);
        CHECK(worker.seals==unsigned(enabled));CHECK(pumps==(joined?0u:3u));
        CHECK(result.stored==(!enabled || (joined && stored)));
    }
}

int main(){appLifecycle();maps();saveFailureHandling();std::printf("runtime lifecycle: %u checks, 0 failures\n",checks);}
