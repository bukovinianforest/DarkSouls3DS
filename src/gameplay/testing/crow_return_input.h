#pragma once
#include "burg_input_test.h"
#include "gameplay/progression/crow_nest.h"
#include "crow_world_input.h"
namespace ds::gameplay {
// Explicitly selected isolated HID scenarios. Observes the real nest/map state;
// does not call event, cinematic, map, reward or actor functions.
class CrowReturnInput {
public:
    struct View {Vec3 feet{};uint32_t map=0;bool alive=false,grounded=false,available=false;CrowNest::Phase phase=CrowNest::Phase::Idle;CharacterState state=CharacterState::Idle;};
    struct Input {Vec3 direction{};bool a=false,exit=false,run=false,jump=false;};
    static bool fixture(int mode,const char* data,const char* save) {
        return mode>=1 && mode<=6 && BurgInputTest::isolated(data,save);
    }
    Input tick(float dt,const View& v,int mode) {
        Input out;
        if(!(dt>0) || !std::isfinite(dt) || !v.alive || !std::isfinite(v.feet.x))return out;
        elapsed_+=dt;tap_-=dt;
        if(!initial_map_)initial_map_=v.map;
        if(elapsed_>(mode==6?300:80) || (v.map!=1801 && v.map!=1002)) {failed_=true;out.exit=true;return out;}
        if(elapsed_<2)return out;
        if(v.map!=initial_map_) {arrival_time_+=dt;if(arrival_time_>8)out.exit=true;return out;}
        if(mode==6 && !world_.complete()) {
            if(v.map!=1002){failed_=true;out.exit=true;return out;}
            const CrowWorldInput::View view{v.feet,v.state,v.alive,v.grounded};
            const auto input=world_.tick(world_dt_,view);world_dt_=0;
            out.direction=input.direction;out.run=input.run;out.jump=input.jump;out.exit=input.exit;
            failed_|=world_.failed();
            if(!world_.complete())return out;
        }
        if(mode==4 || mode==5) {
            // Native NVM, allow_unknown=false / allow_ladder=false. This is a
            // PARTIAL route, explicitly not a claim of bonfire->nest acceptance.
            // The player controller may reject even these surface waypoints.
            static const Vec3 route[]={
                {-47.408581f,-59.826347f,-53.299519f},{-45.577816f,-59.575195f,-56.426556f},
                {-39.653999f,-57.227226f,-63.283970f},{-40.606491f,-55.567070f,-72.102631f},
                {-40.904613f,-54.683971f,-79.750366f},{-42.136154f,-55.963043f,-86.023254f},
                {-44.683399f,-55.963043f,-89.675545f},{-48.861794f,-54.487301f,-91.984085f},
                {-48.626686f,-54.487320f,-93.263214f},{-46.544006f,-52.071297f,-99.656227f},
                {-45.924454f,-52.071297f,-99.528137f},{-45.957687f,-49.446251f,-94.790474f},
                {-45.649811f,-49.446812f,-94.330048f},{-44.142822f,-49.446812f,-94.068283f},
                {-42.749851f,-49.446251f,-100.910698f}};
            // A second ordinary approach follows native walk surfaces to the
            // native portal midpoints at the two stair turns (full funnel
            // shortcuts cross real landing edges). Stop outside lift1021000,
            // before its unsupported shaft. Never invent an elevator activation.
            static const Vec3 lift_route[]={
                {-47.408581f,-59.826347f,-53.299519f},{-45.577816f,-59.575195f,-56.426556f},
                {-43.721920f,-58.818779f,-58.482174f},{-30.182659f,-54.844875f,-72.080978f},
                {-29.895140f,-54.817966f,-72.599586f},{-23.898825f,-53.144379f,-85.167175f},
                {-23.729294f,-52.886234f,-85.939468f},
                {-23.359283f,-52.687180f,-86.004852f},
                {-23.022461f,-52.499203f,-86.133377f},
                {-22.666500f,-52.325523f,-86.190491f},
                {-21.992851f,-51.949566f,-86.447540f},
                {-21.280926f,-51.602203f,-86.561752f},
                {-20.093136f,-50.917007f,-86.880005f},
                {-18.905342f,-50.231873f,-87.198273f},
                {-17.549435f,-50.232430f,-87.003876f},
                {-17.974310f,-50.232445f,-88.817947f},
                {-18.396214f,-50.232826f,-89.309593f},
                {-17.235607f,-50.233021f,-90.691193f},
                {-17.240543f,-50.233025f,-91.307602f},
                {-17.240540f,-50.119915f,-91.504700f},
                {-17.240536f,-50.006805f,-91.701797f},
                {-17.240536f,-49.893700f,-91.898888f},
                {-17.240532f,-49.780590f,-92.095978f},
                {-17.240482f,-48.498703f,-94.329727f},
                {-17.240479f,-47.216808f,-96.563469f},
                {-17.240482f,-47.216812f,-97.629745f},
                {-17.240513f,-47.216812f,-98.805130f},
                {-17.240517f,-45.848408f,-101.118225f},
                {-17.279558f,-44.480003f,-103.322205f},
                {-17.247580f,-44.480003f,-104.257721f},
                {-17.256733f,-44.480003f,-105.691513f},
                {-16.285164f,-44.480003f,-106.184723f},
                {-14.435658f,-44.480003f,-107.685013f},
                {-13.915688f,-44.480003f,-108.024506f},
                {-13.703869f,-44.480003f,-108.024124f},
                {-13.492051f,-44.480003f,-108.022995f},
                {-13.191699f,-44.480003f,-108.022858f},
                {-12.891345f,-44.480003f,-108.022568f},
                {-12.608573f,-44.480003f,-108.022446f},
                {-12.325793f,-44.480003f,-108.022156f},
                {-12.120547f,-44.480003f,-108.021591f},
                {-11.915301f,-44.480003f,-108.021324f},
            };
            const Vec3* points=mode==5?lift_route:route;
            const unsigned count=mode==5?sizeof(lift_route)/sizeof(*lift_route):sizeof(route)/sizeof(*route);
            if(v.map!=1002 || waypoint_>=count) {segment_complete_=v.map==1002 && waypoint_>=count;failed_=true;out.exit=true;return out;}
            Vec3 delta=points[waypoint_]-v.feet;const float vertical=std::fabs(delta.y);delta.y=0;
            if(length(delta)<.5f && vertical<.8f){++waypoint_;anchor_=v.feet;blocked_=0;return out;}
            if(length(v.feet-anchor_)>.2f){anchor_=v.feet;blocked_=0;}else blocked_+=dt;
            if(length(delta)>.05f)out.direction=normalize(delta);
            if(blocked_>8){failed_=true;out.exit=true;}
            return out;
        }
        if(mode==3 && cancelled_) {arrival_time_+=dt;if(v.phase==CrowNest::Phase::Idle && arrival_time_>4)out.exit=true;return out;}
        if(v.phase==CrowNest::Phase::Failed) {failed_=true;out.exit=true;return out;}
        if(v.phase==CrowNest::Phase::Wait) {
            waiting_+=dt;
            if(mode==3 && waiting_>1 && tap_<=0){out.a=true;tap_=2;cancelled_=true;}
            return out;
        }
        if(v.phase!=CrowNest::Phase::Idle)return out;
        if(v.available && tap_<=0){out.a=true;tap_=2;return out;}
        const auto* nest=CrowNest::nest(v.map);if(!nest){failed_=true;out.exit=true;return out;}
        // Layer A starts on an explicitly labeled source-valid near-nest fixture.
        // A full world route uses a separate source-NVM waypoint scenario.
        Vec3 delta=Vec3(nest->x,v.feet.y,nest->z)-v.feet;
        if(length(delta)>4 || !v.grounded) {failed_=true;out.exit=true;return out;}
        if(length(delta)>.1f)out.direction=normalize(delta);
        return out;
    }
    bool failed()const{return failed_;}
    float seconds()const{return elapsed_;}
    unsigned waypoint()const{return waypoint_;}
    bool segmentComplete()const{return segment_complete_;}
    void simulated(float dt){world_dt_=dt;}
    const CrowWorldInput& world()const{return world_;}
private:
    uint32_t initial_map_=0;float elapsed_=0,tap_=0,waiting_=0,arrival_time_=0;
    bool cancelled_=false,failed_=false,segment_complete_=false;
    unsigned waypoint_=0;Vec3 anchor_{};float blocked_=0;
    CrowWorldInput world_;float world_dt_=0;
};
}
