// Generated from local DSR by dsconv.gameplay.self_effects.
#pragma once
#include <cstdint>
namespace ds::gameplay::effect_source {
enum Cure : uint8_t { kCurePoison=1, kCureToxic=2, kCureBleed=4, kCureCurse=8 };
// SpEffectParam of a used good or a cast spell on its user. source: goods id (a spell's Magic id is its goods id).
// duration 0: one application. hp / hp_rate: HP and percent of maximum HP per application, + heals; timed rows
// apply them every interval. attack: rate on every channel; cut: damage rate of physical, magic, fire, lightning.
// stamina: added recovery per second. state: SpEffectParam.stateInfo. adjust: hp grows with the catalyst.
// duration < 0: until the runtime ends it. sight, hearing: percent taken from every enemy's eye distance and from
// every noise. walk: no run, dash or jump; iron: the feet of an overloaded one, no jump. slot: 0 the one buff
// (spCategory 10001), 1 the light (20), 2 the left-hand shield (10006), whose own magic cut and stability it changes.
// mend: durability given back to everything worn. area: metres around the caster in which others are under it too.
struct Effect {
    uint32_t source,effect; float duration,interval; int32_t hp; float hp_rate,attack,cut[4],stamina;
    uint16_t state; uint8_t cures; bool adjust; uint8_t sight,hearing; bool walk; uint8_t slot; bool iron;
    uint16_t mend; float stability,area;
};
enum State : uint16_t { kStateUnseen=8, kStateSilence=24, kStateFeather=47, kStateDisguise=95, kStateLight=147, kStateShield=158, kStateRetort=170 };
inline constexpr Effect kEffects[]={
    {230,3041,30.0f,0.0299999993f,3,-0.0f,1.0f,{1.0f,1.0f,1.0f,1.0f},0.0f,50,0,false,0,0,false,0,false,0,1.0f,0.0f},
    {240,3000,0.0f,0.0f,0,100.0f,1.0f,{1.0f,1.0f,1.0f,1.0f},0.0f,0,7,false,0,0,false,0,false,0,1.0f,0.0f},
    {260,3040,60.0f,0.0f,0,-0.0f,1.0f,{1.0f,1.0f,1.0f,1.0f},40.0f,75,0,false,0,0,false,0,false,0,1.0f,0.0f},
    {270,3051,0.0f,0.0f,0,0.0f,1.0f,{1.0f,1.0f,1.0f,1.0f},0.0f,6,4,false,0,0,false,0,false,0,1.0f,0.0f},
    {272,3061,0.0f,0.0f,0,0.0f,1.0f,{1.0f,1.0f,1.0f,1.0f},0.0f,2,3,false,0,0,false,0,false,0,1.0f,0.0f},
    {274,3090,0.0f,0.0f,0,0.0f,1.0f,{1.0f,1.0f,1.0f,1.0f},0.0f,118,8,false,0,0,false,0,false,0,1.0f,0.0f},
    {275,3091,0.0f,0.0f,0,0.0f,1.0f,{1.0f,1.0f,1.0f,1.0f},0.0f,198,0,false,0,0,false,0,false,0,1.0f,0.0f},
    {312,3180,300.0f,0.0f,0,-0.0f,1.0f,{1.0f,1.0f,1.0f,1.0f},0.0f,157,0,false,0,0,false,0,false,0,1.0f,0.0f},
    {3300,1040,15.0f,0.0f,0,-0.0f,1.0f,{1.0f,0.300000012f,1.0f,1.0f},0.0f,158,0,false,0,0,false,2,false,0,1.20000005f,0.0f},
    {3310,1050,15.0f,0.0f,0,-0.0f,1.0f,{0.0f,0.0f,0.0f,0.0f},0.0f,204,0,false,0,0,false,2,false,0,1.5f,0.0f},
    {3410,530,30.0f,0.0f,0,-0.0f,1.0f,{1.0f,1.0f,1.0f,1.0f},0.0f,8,0,false,90,0,false,0,false,0,1.0f,0.0f},
    {3500,620,300.0f,0.0f,0,-0.0f,1.0f,{1.0f,1.0f,1.0f,1.0f},0.0f,147,0,false,0,0,false,1,false,0,1.0f,0.0f},
    {3510,540,30.0f,0.0f,0,-0.0f,1.0f,{1.0f,1.0f,1.0f,1.0f},0.0f,54,0,false,0,100,false,0,false,0,1.0f,0.0f},
    {3530,1330,0.0f,0.0f,0,0.0f,1.0f,{1.0f,1.0f,1.0f,1.0f},0.0f,146,0,false,0,0,false,0,false,150,1.0f,0.0f},
    {3540,640,45.0f,0.0f,0,-0.0f,1.0f,{1.0f,1.0f,1.0f,1.0f},0.0f,47,0,false,0,0,false,0,false,0,1.0f,0.0f},
    {3550,1500,-1.0f,0.0f,0,-0.0f,1.0f,{1.0f,1.0f,1.0f,1.0f},0.0f,95,0,false,100,100,true,0,false,0,1.0f,0.0f},
    {3600,1340,0.0f,0.0f,0,0.0f,1.0f,{1.0f,1.0f,1.0f,1.0f},0.0f,116,8,false,0,0,false,0,false,0,1.0f,0.0f},
    {3610,1303,0.0f,0.0f,0,0.0f,1.0f,{1.0f,1.0f,1.0f,1.0f},0.0f,5,7,false,0,0,false,0,false,0,1.0f,0.0f},
    {4300,1130,30.0f,0.0f,0,-0.0f,1.0f,{0.600000024f,1.0f,1.0f,1.45000005f},0.0f,134,0,false,0,0,false,0,true,0,1.0f,0.0f},
    {4310,1120,60.0f,0.0f,0,-0.0f,1.0f,{1.0f,1.0f,0.550000012f,1.0f},0.0f,41,0,false,0,0,false,0,false,0,1.0f,0.0f},
    {4400,1090,100.0f,1.0f,0,-1.0f,1.39999998f,{1.0f,1.0f,1.0f,1.0f},30.0f,200,0,false,0,0,false,0,false,0,1.0f,0.0f},
    {5000,1400,0.0f,0.0f,300,-0.0f,1.0f,{1.0f,1.0f,1.0f,1.0f},0.0f,0,0,true,0,0,false,0,false,0,1.0f,0.0f},
    {5010,1420,0.0f,0.0f,800,-0.0f,1.0f,{1.0f,1.0f,1.0f,1.0f},0.0f,0,0,true,0,0,false,0,false,0,1.0f,0.0f},
    {5020,1410,0.0f,0.0f,800,-0.0f,1.0f,{1.0f,1.0f,1.0f,1.0f},0.0f,0,0,true,0,0,false,0,false,0,1.0f,0.0f},
    {5030,1430,0.0f,0.0f,600,-0.0f,1.0f,{1.0f,1.0f,1.0f,1.0f},0.0f,0,0,true,0,0,false,0,false,0,1.0f,0.0f},
    {5040,570,60.0f,1.0f,10,-0.0f,1.0f,{1.0f,1.0f,1.0f,1.0f},0.0f,50,0,false,0,0,false,0,false,0,1.0f,0.0f},
    {5050,570,60.0f,1.0f,10,-0.0f,1.0f,{1.0f,1.0f,1.0f,1.0f},0.0f,50,0,false,0,0,false,0,false,0,1.0f,0.0f},
    {5400,550,30.0f,0.0f,0,-0.0f,1.0f,{1.0f,1.0f,1.0f,1.0f},0.0f,133,0,false,0,0,false,0,false,0,1.0f,0.0f},
    {5600,1160,40.0f,0.0f,0,-0.0f,1.0f,{1.0f,0.699999988f,1.0f,1.0f},0.0f,29,0,false,0,0,false,0,false,0,1.0f,0.0f},
    {5610,1170,40.0f,0.0f,0,-0.0f,1.0f,{1.0f,0.100000001f,1.0f,1.0f},0.0f,40,0,false,0,0,false,0,false,0,1.0f,0.0f},
    {5700,1800,60.0f,0.0f,0,-0.0f,1.0f,{1.0f,1.0f,1.0f,1.0f},0.0f,170,0,false,0,0,false,0,false,0,1.0f,0.0f},
    {5810,610,30.0f,0.0f,0,-0.0f,1.0f,{1.0f,1.0f,1.0f,1.0f},0.0f,24,0,false,0,0,false,0,false,0,1.0f,10.0f},
};
inline const Effect* effect(uint32_t source) { for(const auto& e:kEffects)if(e.source==source)return &e;return nullptr; }
// goodsUseAnim clip of c0000 and its TAE65 item cue.
struct Goods { uint32_t goods,clip; float commit; };
inline constexpr Goods kGoods[]={
    {230,7500,1.0333333f},
    {240,7500,1.0333333f},
    {260,7500,1.0333333f},
    {270,7500,1.0333333f},
    {272,7500,1.0333333f},
    {274,7500,1.0333333f},
    {275,7500,1.0333333f},
    {312,7570,1.76666665f},
};
inline const Goods* goods(uint32_t id) { for(const auto& g:kGoods)if(g.goods==id)return &g;return nullptr; }
} // namespace ds::gameplay::effect_source
