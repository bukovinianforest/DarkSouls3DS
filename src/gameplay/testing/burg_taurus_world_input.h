#pragma once
#include "gameplay/character/character_controller.h"
namespace ds::gameplay {
// M7.5 bounded development input only. Source NVM portals + accepted ordinary
// ambush approach. Fog traversal is owned by the actual source action7410.
// No mutable gameplay/actor/progression reference is exposed to this driver.
class BurgTaurusWorldInput {
public:
    struct View {Vec3 feet{};CharacterState state=CharacterState::Idle;uint32_t action=0,boss_decisions=0;bool alive=false,grounded=false,fog_prompt=false,activated=false;};
    struct Input {Vec3 direction{};bool a=false,exit=false;};
    enum class Phase:uint8_t {Walk,Fog,ObserveBoss,Complete,Failed};
    // Explicit INITIAL diagnostic fixture at the already reviewed pre-fog
    // waypoint. Mode40's ordinary bonfire route always uses the default start0.
    static BurgTaurusWorldInput arenaApproachFixture() {
        BurgTaurusWorldInput result;result.waypoint_=kAfterFog-1;return result;
    }
    Input tick(float dt,const View& v) {
        Input out;if(!(dt>0) || !std::isfinite(dt))return out;
        elapsed_+=dt;phase_time_+=dt;
        if(!v.alive)return fail("ordinary-player-death");
        if(phase_==Phase::Failed || phase_==Phase::Complete){out.exit=true;return out;}
        if(elapsed_>300)return fail("route-timeout");
        if(phase_==Phase::Fog) {
            action_seen_|=v.action==7410;
            if(action_seen_ && v.action!=7410){phase_=Phase::Walk;phase_time_=0;fog_done_=true;anchor_=v.feet;blocked_=0;}
            else if(phase_time_>10)return fail("source-fog-action-incomplete");
            else return out;
        }
        for(unsigned advance=0;advance<4;++advance) {
            if(waypoint_==kCount) {
                if(phase_!=Phase::ObserveBoss){phase_=Phase::ObserveBoss;phase_time_=0;}
                if(v.activated && v.boss_decisions){phase_=Phase::Complete;out.exit=true;return out;}
                if(phase_time_>30)return fail("source-boss-activation-or-AI-incomplete");
                return out;
            }
            if(waypoint_==kAfterFog && !fog_done_) {
                if(v.fog_prompt){phase_=Phase::Fog;phase_time_=0;action_seen_=false;out.a=true;return out;}
                return fail("source-fog-prompt-unavailable");
            }
            const Vec3 goal=kRoute[waypoint_];Vec3 gap=goal-v.feet;gap.y=0;
            if(length(gap)<.20f && v.grounded && std::fabs(goal.y-v.feet.y)<.50f) {
                ++waypoint_;blocked_=0;anchor_=v.feet;continue;
            }
            if(length(v.feet-anchor_)>.15f){anchor_=v.feet;blocked_=0;}else blocked_+=dt;
            if(blocked_>10)return fail("waypoint-physically-blocked-or-unsupported");
            if(length(gap)>.001f)out.direction=normalize(gap);
            return out;
        }
        return out;
    }
    unsigned waypoint()const{return waypoint_;}
    Phase phase()const{return phase_;}
    bool complete()const{return phase_==Phase::Complete;}
    bool failed()const{return phase_==Phase::Failed;}
    float seconds()const{return elapsed_;}
    const char* reason()const{return reason_;}
    static constexpr unsigned kCount=101,kAfterFog=76;
    inline static const Vec3 kRoute[kCount]={
        {0.025058000f,-10.020000000f,59.302578000f},
        {-4.685202000f,-9.935600000f,69.840286000f},
        {-6.289610000f,-9.931751000f,75.311981000f},
        {-6.715937000f,-9.894456000f,80.426720000f},
        {-6.955850000f,-10.038053000f,85.474785000f},
        {-7.221906000f,-9.875946000f,93.105705000f},
        {-5.735703000f,-9.884539000f,94.664307000f},
        {-3.688191000f,-9.886597000f,96.724884000f},
        {-2.513000000f,-9.889000000f,96.700000000f},
        {-2.585000000f,-9.888000000f,96.190000000f},
        {-1.917000000f,-9.955000000f,95.522000000f},
        {-1.400000000f,-10.023000000f,95.583000000f},
        {5.535801000f,-10.957024000f,88.031235000f},
        {18.371078000f,-5.721889000f,98.871048000f},
        {19.538715000f,-5.721854000f,99.321472000f},
        {27.951590000f,-5.726854000f,99.031792000f},
        {34.215549000f,-9.143225000f,101.216179000f},
        {35.171516000f,-9.149717000f,102.660545000f},
        {38.358704000f,-5.312157000f,113.982124000f},
        {49.923355000f,0.869003000f,113.499252000f},
        {52.827812000f,0.906851000f,113.823486000f},
        {52.553634645f,0.849163655f,114.112785340f},
        {53.450368880f,0.866080405f,113.986705780f},
        {53.800123215f,1.066984860f,113.597179410f},
        {54.071752550f,1.267597435f,113.330390930f},
        {54.278848650f,1.450627150f,112.873428345f},
        {54.450965885f,1.450440645f,113.044410705f},
        {54.693353655f,1.632779185f,112.807914730f},
        {55.214389800f,1.914553765f,112.538520810f},
        {55.592224120f,2.196298480f,112.344253540f},
        {56.113260270f,2.478073835f,112.074844360f},
        {56.491090775f,2.759819150f,111.880569455f},
        {57.070766450f,3.041593075f,111.799766540f},
        {57.096656800f,3.323338510f,111.853530885f},
        {57.676345825f,3.605113505f,111.772720335f},
        {58.489662170f,3.886857150f,111.603912350f},
        {59.062004090f,4.168629885f,111.720062255f},
        {59.475589755f,4.450373650f,111.804962160f},
        {60.047939300f,4.732149125f,111.921100615f},
        {60.461528775f,5.013894085f,112.006000515f},
        {60.961688995f,5.295189620f,112.305068970f},
        {61.322574615f,5.576455355f,112.521980285f},
        {61.822750090f,5.857747795f,112.821052550f},
        {62.183639525f,6.139011385f,113.037963870f},
        {62.555191040f,6.420790915f,113.485244755f},
        {62.822551730f,6.702540640f,113.808628085f},
        {63.194103245f,6.984314920f,114.255893710f},
        {63.461460115f,7.266058685f,114.579273225f},
        {63.662857055f,7.547832250f,115.123409270f},
        {63.807147980f,7.829576250f,115.516036985f},
        {64.008541110f,8.111350295f,116.060173030f},
        {64.152820590f,8.393095015f,116.452793120f},
        {64.161956790f,8.674869060f,117.031646730f},
        {64.167564395f,8.956612585f,117.448577880f},
        {64.176689150f,9.238389965f,118.027423855f},
        {64.182289125f,9.520137785f,118.444351195f},
        {63.999473570f,9.801235675f,118.991577150f},
        {63.871086120f,10.080737590f,119.380367280f},
        {63.684020995f,10.399224280f,119.892818450f},
        {63.450717925f,10.710268975f,120.224304200f},
        {62.757698055f,10.723729130f,121.025779725f},
        {62.179161070f,10.727507590f,121.730201725f},
        {61.735160825f,10.723295685f,122.209087375f},
        {60.916378020f,11.119481560f,122.665260315f},
        {60.371913910f,11.510704515f,123.085632320f},
        {59.239898680f,12.074805260f,123.296752930f},
        {58.419597625f,12.643252850f,123.447319035f},
        {57.285852435f,13.206250665f,123.270767215f},
        {56.479299550f,13.764785765f,123.141288760f},
        {55.470064165f,14.328338625f,122.599090580f},
        {54.747282030f,14.891829970f,122.208557130f},
        {53.977268220f,15.454410555f,121.363719940f},
        {53.915134430f,15.517951015f,121.295219420f},
        {53.427177430f,16.016939165f,120.757217410f},
        {52.885368350f,16.646343230f,119.707878115f},
        {52.587907790f,17.270478245f,118.876403810f},
        {50.632844925f,17.162644385f,118.243362425f},
        {50.299676895f,17.162613870f,118.315719605f},
        {49.965421675f,17.162562370f,118.382461550f},
        {49.084117890f,16.547524930f,118.841941835f},
        {48.148952485f,15.932495595f,119.023727420f},
        {48.006299975f,15.875869755f,119.087703705f},
        {47.850954055f,15.907134535f,119.363578795f},
        {47.410850525f,15.910010815f,119.427902220f},
        {47.135272975f,15.904976845f,119.452331540f},
        {45.899950025f,15.934058190f,119.227409360f},
        {44.766893385f,15.883160590f,120.349876400f},
        {42.918825150f,15.842198375f,119.407451630f},
        {41.327379225f,15.842197420f,119.671470645f},
        {39.672664640f,15.842197420f,119.820137025f},
        {38.073974610f,15.844946865f,119.977451325f},
        {36.416475295f,15.833516120f,120.079994200f},
        {34.794651030f,15.830767150f,120.168209075f},
        {33.134370805f,15.842197895f,120.224609375f},
        {31.519952775f,15.842197895f,120.278190610f},
        {29.866733550f,15.842197895f,120.200000760f},
        {28.259323120f,15.842197895f,120.125244140f},
        {26.603312495f,15.854900360f,120.000926970f},
        {24.993118290f,15.854900360f,119.880043030f},
        {23.236077310f,15.826639180f,120.711547850f},
        {22.799946000f,15.827402000f,120.700500000f},
    };
private:
    Input fail(const char* reason){reason_=reason;phase_=Phase::Failed;Input out;out.exit=true;return out;}
    Phase phase_=Phase::Walk;unsigned waypoint_=0;float elapsed_=0,phase_time_=0,blocked_=0;
    Vec3 anchor_{};bool fog_done_=false,action_seen_=false;const char* reason_="ordinary-source-route";
};
}
