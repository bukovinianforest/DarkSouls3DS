#pragma once
#include "engine/math3d.h"
#include <cmath>
#include <cstdint>
#include <cstring>
#include <algorithm>
namespace ds::gameplay {
// Input-only, bounded acceptance route. Waypoints are source-NVM path corners;
// controller collision and ordinary A/B admission remain authoritative.
class BurgInputTest {
public:
    static constexpr int kWorldToTaurus=40;
    static constexpr int kTowerPursuit=41;
    static constexpr int kTaurusVictory=42;
    static constexpr int kWorldTaurusVictory=43;
    static constexpr int kCriticalFixture=44; // isolated initial fixture; one ordinary R1 through queued HID
    static constexpr int kParryFixture=45,kParryMissFixture=46,kBackstepFixture=47,kRollAttackFixture=48,kRunningAttackFixture=49,kBackstepLockedFixture=50;
    static constexpr int kPlungeFixture=51;
    static constexpr int kSeamResidency=52;
    static constexpr int kPlungeMissFixture=53,kPlungeVictoryFixture=54;
    static constexpr int kTaurusDeathRetry=68;
    static constexpr bool equipmentFixture(int mode){return mode>=78 && mode<=82;}
    static constexpr bool rollContactFixture(int mode){return mode>=83 && mode<=88;}
    static constexpr bool worldInteractionFixture(int mode){return mode>=89 && mode<=107;}
    static constexpr bool movesetFixture(int mode){return (mode>=55 && mode<=67) || rollContactFixture(mode);}
    static constexpr bool humanityFixture(int mode){return mode>=69 && mode<=77;}
    static constexpr bool deathHumanityFixture(int mode){return mode>=73 && mode<=77;}
    static constexpr bool worldVictory(int mode){return mode==kWorldTaurusVictory || mode==kTaurusDeathRetry;}
    static constexpr bool combatFixture(int mode){return mode>=44 && mode<=50;}
    static constexpr bool victory(int mode){return mode==kTaurusVictory || worldVictory(mode);}
    static constexpr bool supported(int mode){return (mode>=1 && mode<=32) || (mode>=35 && mode<=kWorldToTaurus) || mode==kTowerPursuit || victory(mode) || combatFixture(mode) || movesetFixture(mode) || humanityFixture(mode) || equipmentFixture(mode) || worldInteractionFixture(mode) || mode==kPlungeFixture || mode==kSeamResidency || mode==kPlungeMissFixture || mode==kPlungeVictoryFixture;}
    struct View { Vec3 feet{}; uint32_t map=0,checkpoint=0; bool alive=false,grounded=false,menu=false; };
    struct Input { Vec3 direction{};bool a=false,b=false,exit=false; };
    enum class Phase { Settle,Walk,Rest,Leave,Done,Failed };
    static bool isolated(const char* data,const char* save) {
        const char* a="sdmc:/3ds/n64to3ds-agent/DarkSouls3DS/luna/assets/";
        const char* s="sdmc:/3ds/n64to3ds-agent/DarkSouls3DS/luna/saves/";
        if(!data||!save||std::strncmp(data,a,std::strlen(a))||std::strncmp(save,s,std::strlen(s)) ||
           std::strstr(data,"..")||std::strstr(save,".."))return false;
        const char* name=save+std::strlen(s);
        // m6- is the hardware test runner's fresh per-run fixture namespace.
        return !std::strncmp(name,"m71-",4)||!std::strncmp(name,"m72-",4)||!std::strncmp(name,"m6-",3);
    }
    Input tick(float dt,const View& v,unsigned mode) {
        Input out;
        if(!std::isfinite(dt)||dt<=0||!v.alive||!std::isfinite(v.feet.x))phase_=Phase::Failed;
        elapsed_+=dt;phase_time_+=dt;tap_-=dt;
        if(elapsed_>180 || phase_time_>150)phase_=Phase::Failed;
        if(phase_==Phase::Failed){out.exit=true;return out;}
        if(v.map==1002) {
            if(mode!=2 || elapsed_>15)phase_=Phase::Failed;
            else if(elapsed_>2)walk(v.feet,Vec3(-48.3f,-33.6f,10.9f),out);
            return out;
        }
        if(v.map!=1001){phase_=Phase::Failed;out.exit=true;return out;}
        switch(phase_) {
        case Phase::Settle:
            if(phase_time_>2&&v.grounded){waypoint_=mode==2?0:mode==3?18:8;enter(Phase::Walk);}break;
        case Phase::Walk:
            if(walk(v.feet,kRoute[waypoint_],out)) {
                if(++waypoint_==sizeof(kRoute)/sizeof(kRoute[0]))enter(Phase::Rest);
            }break;
        case Phase::Rest:
            // A fresh development entry has not earned the source menu gate.
            // Rest/checkpoint still works; do not inject Asylum completion.
            if(v.checkpoint==1012962)enter(Phase::Leave);
            else if(tap_<=0){out.a=true;tap_=1;}
            break;
        case Phase::Leave:
            if(phase_time_>3&&v.menu&&tap_<=0){out.b=true;tap_=1;}
            else if(phase_time_>6&&!v.menu)enter(Phase::Done);
            break;
        case Phase::Done:if(phase_time_>8)out.exit=true;break;
        case Phase::Failed:out.exit=true;break;
        }
        return out;
    }
    Phase phase() const{return phase_;} unsigned waypoint() const{return waypoint_;}
    float elapsed() const{return elapsed_;}
    inline static const Vec3 kRoute[]={
        {-49.2f,-33.1904f,11.35f},{-64.1438f,-23.2746f,21.2811f},
        {-64.7002f,-23.2706f,22.0466f},{-64.3799f,-23.2833f,22.6542f},
        {-56.5582f,-22.7687f,29.7402f},{-53.1989f,-22.7618f,29.5020f},
        {-51.2667f,-22.7648f,31.7916f},{-50.2694f,-21.8443f,33.6789f},
        {-48.6667f,-21.8443f,37.0438f},{-47.5297f,-20.7859f,39.1423f},
        {-42.6041f,-18.8237f,37.6518f},{-24.9054f,-13.3723f,54.3253f},
        {-18.3891f,-13.3375f,63.4951f},{-14.3661f,-13.4046f,67.2798f},
        {-13.5192f,-13.6681f,67.7517f},{-7.5f,-9.9660f,71.f},
        {-5.f,-9.9407f,70.f},{1.f,-10.0204f,59.5f},
        {2.6f,-10.02f,60.8f}};
private:
    static bool walk(const Vec3& p,const Vec3& target,Input& out) {
        Vec3 d=target-p;d.y=0;const float n=length(d);
        if(n<.24f)return true;
        out.direction=d*(std::min(1.f,n*2.f)/n);return false;
    }
    void enter(Phase p){phase_=p;phase_time_=0;}
    Phase phase_=Phase::Settle;unsigned waypoint_=0;
    float elapsed_=0,phase_time_=0,tap_=0;
};
}
