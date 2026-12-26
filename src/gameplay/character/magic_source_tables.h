// Generated from local DSR by dsconv.gameplay.player_magic.
#pragma once
#include <cstdint>
namespace ds::gameplay::magic_source {
enum School : uint8_t { kSorcery=0, kMiracle=1, kPyromancy=2 };
// Magic.refType -> c0000 cast clip; hand 0 = catalyst in the left hand (64xx), 1 = right (65xx).
// cue: TAE64 CastHighlightedMagic start (s); until: its end when the cast goes on for that long, else 0; dummy: its
// DummyPoly; length: last TAE event end (s). pack: the clip pack wp_a<pack> that holds the clips.
// wind: the clip before it, which a cast skill of 1 ends at `soonest`, one of 0 at `latest` (0, 0: only its own end).
// release: a cast that goes round while the button is held ends with this clip.
struct CastClip { uint8_t motion,hand,pack; uint32_t clip; float cue,until; int32_t dummy; float length; uint32_t wind; float soonest,latest; uint32_t release; };
inline constexpr CastClip kCastClips[]={
    {0,0,200,6400,0.400000006f,0.0f,3,1.70000005f,6200,0.333333343f,1.89999998f,0},
    {0,1,200,6500,0.400000006f,0.0f,1,1.70000005f,6300,0.333333343f,1.89999998f,0},
    {1,0,201,6401,0.366666675f,0.0f,120,2.26666665f,6201,0.0f,0.0f,0},
    {1,1,201,6401,0.366666675f,0.0f,120,2.26666665f,6201,0.0f,0.0f,0},
    {2,0,202,6402,0.666666687f,0.0f,3,1.83333337f,6202,0.0f,0.0f,0},
    {2,1,202,6502,0.666666687f,0.0f,1,2.0f,6302,0.0f,0.0f,0},
    {3,0,203,6403,0.666666687f,0.0f,7,3.5f,6203,0.0f,0.0f,0},
    {3,1,203,6503,0.666666687f,0.0f,7,3.5f,6303,0.0f,0.0f,0},
    {4,0,203,6403,0.666666687f,0.0f,7,3.5f,6203,0.0f,0.0f,0},
    {4,1,203,6503,0.666666687f,0.0f,7,3.5f,6303,0.0f,0.0f,0},
    {5,0,204,6404,0.766666651f,0.0f,3,2.0f,6204,0.600000024f,1.33333337f,0},
    {5,1,204,6504,0.766666651f,0.0f,1,2.0f,6304,0.600000024f,1.33333337f,0},
    {6,0,205,6405,0.5f,0.0f,3,2.16666675f,6205,0.0f,0.0f,0},
    {6,1,205,6505,0.5f,0.0f,1,2.16666675f,6305,0.0f,0.0f,0},
    {8,0,207,6407,0.13333334f,0.0f,132,2.13333344f,6207,0.300000012f,0.966666639f,0},
    {8,1,207,6507,0.13333334f,0.0f,132,2.13333344f,6307,0.300000012f,0.966666639f,0},
    {9,0,208,6408,0.5f,0.0f,7,2.29999995f,6208,0.0f,0.0f,0},
    {9,1,208,6508,0.5f,0.0f,7,2.29999995f,6308,0.0f,0.0f,0},
    {10,0,209,6409,1.23333335f,3.4000001f,3,4.66666651f,6209,1.0f,1.89999998f,0},
    {10,1,209,6509,1.23333335f,3.4000001f,1,4.66666651f,6309,1.0f,1.89999998f,0},
    {11,0,210,6410,0.666666687f,0.0f,3,2.76666665f,6210,0.0f,0.0f,0},
    {11,1,210,6510,0.766666651f,0.0f,1,2.86666656f,6310,0.0f,0.0f,0},
    {12,0,222,6422,0.366666675f,0.0f,8,1.73333335f,6222,0.0f,0.0f,0},
    {12,1,222,6422,0.366666675f,0.0f,8,1.73333335f,6222,0.0f,0.0f,0},
    {13,0,211,6411,0.466666669f,0.0f,3,1.73333335f,6211,0.0f,0.0f,0},
    {13,1,211,6511,0.466666669f,0.0f,1,2.33333325f,6311,0.0f,0.0f,0},
    {15,0,214,6414,0.233333334f,0.0f,8,2.5f,6214,0.0f,0.0f,0},
    {15,1,214,6414,0.233333334f,0.0f,8,2.5f,6214,0.0f,0.0f,0},
    {16,0,215,6415,0.733333349f,1.9666667f,3,3.86666656f,6215,0.0f,0.0f,0},
    {16,1,215,6515,0.733333349f,1.9666667f,1,3.86666656f,6315,0.0f,0.0f,0},
    {17,0,216,6516,0.333333343f,0.0f,7,2.5f,6316,0.0f,0.0f,0},
    {17,1,216,6516,0.333333343f,0.0f,7,2.5f,6316,0.0f,0.0f,0},
    {18,0,217,6417,0.733333349f,0.0f,8,2.4666667f,6217,0.0f,0.0f,0},
    {18,1,217,6417,0.733333349f,0.0f,8,2.4666667f,6217,0.0f,0.0f,0},
    {19,0,218,6418,0.833333313f,0.0f,3,2.26666665f,6218,1.0f,1.93333328f,0},
    {19,1,218,6518,0.833333313f,0.0f,1,2.26666665f,6318,1.0f,1.93333328f,0},
    {20,0,219,6419,0.300000012f,0.0f,3,2.0666666f,6219,0.0f,0.0f,0},
    {20,1,219,6519,0.300000012f,0.0f,1,2.0666666f,6319,0.0f,0.0f,0},
    {22,0,224,6424,0.400000006f,0.0f,3,1.70000005f,6224,1.0f,1.89999998f,0},
    {22,1,224,6524,0.400000006f,0.0f,1,1.70000005f,6324,1.0f,1.89999998f,0},
    {23,0,225,6425,0.0f,2.0666666f,3,2.0666666f,6225,0.333333343f,1.89999998f,6625},
    {23,1,225,6525,0.0f,2.0666666f,1,2.0666666f,6325,0.333333343f,1.89999998f,6725},
    {24,0,226,6426,0.433333337f,1.73333335f,3,3.33333325f,6226,0.333333343f,1.89999998f,0},
    {24,1,226,6526,0.433333337f,1.73333335f,1,3.33333325f,6326,0.333333343f,1.89999998f,0},
};
// Failed cast (ESD state 132), by hand.
constexpr uint32_t kFailedClips[2]={6299,6399};
constexpr float kFailedLength[2]={4.13333321f,4.13333321f};
// The cast skill is 0 up to the first dexterity and 1 from the second on (Magic.analogDexiterityMin, Max).
constexpr uint8_t kSkillFrom=20,kSkillTo=45;
// The point a metre along the forward of a cast dummy, in the bind pose of c0000 (the bullets that do not aim).
struct Muzzle { int32_t dummy; float ahead[3]; };
inline constexpr Muzzle kMuzzles[]={
    {1,{-0.754629612f,1.37991107f,1.02989143f}},
    {3,{1.71976286f,1.37991107f,0.0272430267f}},
    {7,{-7.10542736e-15f,1.54340553f,1.05559023f}},
    {8,{-4.65663952e-10f,1.28598976f,1.2132441f}},
    {120,{-0.754629612f,1.37991107f,1.0129038f}},
    {132,{0.0f,1.20474005f,1.13965976f}},
};
enum Kind : uint8_t { kShot=0, kBurst=1, kSelf=2, kWeaponBuff=3, kOrbs=4, kFlow=5, kReturn=6 };
// Magic row. kShot/kBurst: its Bullet, the HitBulletID child that blasts and the AtkParam_Pc of the one that hurts;
// pierce: isPenetrate; expiry: the child also starts at the end of the bullet's life. kSelf: effect_source;
// kWeaponBuff: coating_source. kOrbs: the shot of one soul mass; the rest is in kOrbTable. kFlow: kFlows. homing: degrees per second toward the locked target, after homing_begin metres
// and until homing_stop metres from it.
struct Spell {
    uint32_t id; uint16_t uses; uint8_t slots,intelligence,faith,school,motion,kind;
    uint32_t bullet,child,attack; float physical,magic,fire,lightning,stamina,poise; uint8_t level;
    float initial,maximum,minimum,accel_time,acceleration,lifetime,range,radius,homing,homing_begin,homing_stop,gravity;
    float blast,blast_max,spread,life; bool pierce,expiry; uint32_t effect;
    // pellets, fan, far_gravity (rows without them: one pellet, no fan, gravity all the way): a shot of `pellets` bullets, `fan` degrees
    // apart, centred on the aim; far_gravity (>= 0) is the gravity beyond `range`, gravity the one before it.
    uint8_t pellets=1; float fan=0,far_gravity=-1;
};
inline constexpr Spell kSpells[]={
    {3000,30,1,10,0,0,0,0,3000,0,10000,0.0f,110.0f,0.0f,0.0f,100.0f,20.0f,1,4.0f,30.0f,4.0f,0.319999993f,40.0f,1.10000002f,20.0f,0.100000001f,40.0f,1.0f,1.0f,0.0f,0.0f,0.0f,0.0f,0.0f,false,false,0},
    {3010,20,1,14,0,0,0,0,3010,0,10010,0.0f,150.0f,0.0f,0.0f,100.0f,20.0f,1,4.0f,30.0f,4.0f,0.319999993f,40.0f,1.10000002f,20.0f,0.100000001f,40.0f,1.0f,1.0f,0.0f,0.0f,0.0f,0.0f,0.0f,false,false,0},
    {3020,12,1,12,0,0,22,0,3020,0,10020,0.0f,200.0f,0.0f,0.0f,200.0f,80.0f,2,4.0f,30.0f,4.0f,0.319999993f,40.0f,1.10000002f,20.0f,0.100000001f,40.0f,1.0f,1.0f,0.0f,0.0f,0.0f,0.0f,0.0f,false,false,0},
    {3030,8,1,16,0,0,22,0,3030,0,10030,0.0f,240.0f,0.0f,0.0f,200.0f,80.0f,2,4.0f,30.0f,4.0f,0.319999993f,40.0f,1.10000002f,20.0f,0.100000001f,40.0f,1.0f,1.0f,0.0f,0.0f,0.0f,0.0f,0.0f,false,false,0},
    {3040,10,1,18,0,0,0,4,3050,0,10050,0.0f,95.0f,0.0f,0.0f,100.0f,15.0f,1,4.0f,10.0f,4.0f,0.319999993f,40.0f,1.10000002f,10.0f,0.100000001f,20.0f,1.0f,1.0f,0.0f,0.0f,0.0f,0.0f,0.0f,false,false,0},
    {3050,10,1,24,0,0,0,4,3070,0,10070,0.0f,115.0f,0.0f,0.0f,100.0f,15.0f,2,4.0f,10.0f,4.0f,0.319999993f,40.0f,1.10000002f,10.0f,0.100000001f,20.0f,1.0f,1.0f,0.0f,0.0f,0.0f,0.0f,0.0f,false,false,0},
    {3060,4,1,36,0,0,0,0,3080,0,10080,0.0f,300.0f,0.0f,0.0f,300.0f,80.0f,2,4.0f,30.0f,4.0f,0.319999993f,40.0f,1.10000002f,20.0f,0.100000001f,40.0f,1.0f,1.0f,0.0f,0.0f,0.0f,0.0f,0.0f,true,false,0},
    {3070,4,1,44,0,0,0,0,3090,0,10090,0.0f,360.0f,0.0f,0.0f,300.0f,80.0f,3,4.0f,30.0f,4.0f,0.319999993f,40.0f,1.10000002f,20.0f,0.100000001f,40.0f,1.0f,1.0f,0.0f,0.0f,0.0f,0.0f,0.0f,true,false,0},
    {3100,5,1,10,0,0,1,3,0,0,0,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,false,false,1000},
    {3110,3,1,15,0,0,1,3,0,0,0,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,false,false,1010},
    {3120,3,1,25,0,0,1,3,0,0,0,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,false,false,1020},
    {3300,5,1,10,0,0,17,2,0,0,0,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,false,false,1040},
    {3310,3,1,15,0,0,17,2,0,0,0,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,false,false,1050},
    {3400,3,1,14,0,0,1,3,0,0,0,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,false,false,1060},
    {3410,3,1,14,0,0,2,2,0,0,0,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,false,false,530},
    {3500,3,1,14,0,0,20,2,0,0,0,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,false,false,620},
    {3510,6,1,15,0,0,2,2,0,0,0,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,false,false,540},
    {3520,20,1,10,0,0,0,5,2200,2210,0,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0,30.0f,50.0f,0.0f,0.0f,0.0f,0.600000024f,0.0f,0.0500000007f,0.0f,0.0f,0.0f,0.0f,0.0500000007f,0.0500000007f,0.0f,3.0f,false,true,0},
    {3530,1,1,14,0,0,2,2,0,0,0,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,false,false,1330},
    {3540,10,1,15,0,0,2,2,0,0,0,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,false,false,640},
    {3550,11,1,14,0,0,13,2,0,0,0,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,false,false,0},
    {3600,4,1,16,0,0,2,2,0,0,0,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,false,false,1340},
    {3610,4,1,16,0,0,2,2,0,0,0,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,false,false,0},
    {3710,12,1,16,0,0,22,0,14000,0,25000,150.0f,170.0f,0.0f,0.0f,300.0f,80.0f,3,30.0f,30.0f,15.0f,0.100000001f,-60.0f,1.20000005f,25.0f,0.400000006f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,false,false,0},
    {3720,6,1,16,0,0,0,0,14100,0,26000,100.0f,110.0f,0.0f,0.0f,70.0f,15.0f,2,25.0f,25.0f,15.0f,0.0f,-100.0f,1.5f,15.0f,0.200000003f,0.0f,0.0f,0.0f,1.5f,0.0f,0.0f,0.0f,0.0f,false,false,0,7,6.0f,9.80000019f},
    {3730,2,1,18,0,0,22,5,14200,14210,0,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0,12.0f,12.0f,0.0f,0.0f,0.0f,4.0f,20.0f,0.200000003f,10.0f,0.0f,0.0f,10.0f,1.0f,3.0f,1.5f,6.0f,true,true,0},
    {3740,3,2,32,0,0,22,4,14310,0,27000,120.0f,130.0f,0.0f,0.0f,125.0f,16.0f,2,4.0f,4.0f,4.0f,0.0f,0.0f,4.5f,100.0f,0.100000001f,240.0f,0.0f,0.600000024f,0.0f,0.0f,0.0f,0.0f,0.0f,false,false,0},
    {4000,8,1,0,0,2,5,0,6000,6010,13000,0.0f,0.0f,200.0f,0.0f,150.0f,40.0f,3,15.0f,15.0f,15.0f,0.0f,0.0f,0.5f,10.0f,0.25f,10.0f,0.0f,0.0f,9.80000019f,0.200000003f,1.0f,0.5f,0.5f,false,true,0},
    {4010,6,1,0,0,2,5,0,6100,6110,13010,0.0f,0.0f,245.0f,0.0f,150.0f,60.0f,3,15.0f,15.0f,15.0f,0.0f,0.0f,0.5f,10.0f,0.25f,10.0f,0.0f,0.0f,9.80000019f,0.200000003f,1.20000005f,0.5f,0.5f,false,true,0},
    {4020,4,1,0,0,2,5,0,6200,6210,13020,0.0f,0.0f,300.0f,0.0f,150.0f,80.0f,3,15.0f,15.0f,15.0f,0.0f,0.0f,0.5f,10.0f,0.25f,10.0f,0.0f,0.0f,9.80000019f,0.200000003f,1.39999998f,0.5f,0.5f,false,true,0},
    {4030,20,1,0,0,2,10,5,8000,8010,15000,0.0f,0.0f,320.0f,0.0f,500.0f,90.0f,7,0.0f,0.0f,0.0f,0.0f,0.0f,1.0f,0.0f,0.5f,0.0f,0.0f,0.0f,0.0f,1.0f,1.0f,0.0f,1.0f,false,true,0},
    {4040,20,1,0,0,2,10,5,8100,8110,15010,0.0f,0.0f,390.0f,0.0f,500.0f,90.0f,7,0.0f,0.0f,0.0f,0.0f,0.0f,1.0f,0.0f,0.5f,0.0f,0.0f,0.0f,0.0f,1.0f,1.0f,0.0f,1.0f,false,true,0},
    {4050,80,1,0,0,2,23,5,11200,0,21000,0.0f,0.0f,55.0f,0.0f,0.0f,0.0f,0,5.0f,5.0f,5.0f,0.0f,0.0f,1.0f,6.0f,0.300000012f,10.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,false,false,0},
    {4060,80,1,0,0,2,24,5,11300,0,22000,0.0f,0.0f,260.0f,0.0f,100.0f,20.0f,3,5.0f,5.0f,5.0f,0.0f,0.0f,1.10000002f,0.0f,0.25f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,true,false,0},
    {4100,16,1,0,0,2,8,0,7000,7010,14000,0.0f,0.0f,180.0f,0.0f,100.0f,40.0f,2,50.0f,50.0f,50.0f,0.0f,0.0f,0.0500000007f,0.0f,0.200000003f,10.0f,0.0f,0.0f,0.0f,0.600000024f,0.600000024f,0.0f,0.300000012f,false,true,0},
    {4110,8,1,0,0,2,8,0,7100,7110,14010,0.0f,0.0f,240.0f,0.0f,100.0f,40.0f,2,50.0f,50.0f,50.0f,0.0f,0.0f,0.0500000007f,0.0f,0.200000003f,10.0f,0.0f,0.0f,0.0f,0.800000012f,0.800000012f,0.0f,0.300000012f,false,true,0},
    {4200,3,1,0,0,2,9,5,2500,2510,0,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0,15.0f,50.0f,0.0f,0.0f,0.0f,4.0f,0.0f,0.200000003f,0.0f,0.0f,0.0f,10.0f,1.0f,3.0f,1.5f,6.0f,true,true,0},
    {4210,1,1,0,0,2,9,5,2600,2610,0,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0,15.0f,50.0f,0.0f,0.0f,0.0f,4.0f,0.0f,0.200000003f,0.0f,0.0f,0.0f,10.0f,1.0f,3.0f,1.5f,6.0f,true,true,0},
    {4220,2,1,0,0,2,9,5,3300,3310,0,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0,15.0f,50.0f,0.0f,0.0f,0.0f,4.0f,0.0f,0.200000003f,0.0f,0.0f,0.0f,10.0f,1.0f,3.0f,1.5f,6.0f,true,true,0},
    {4300,3,1,0,0,2,6,2,0,0,0,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,false,false,0},
    {4310,3,1,0,0,2,6,2,0,0,0,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,false,false,1120},
    {4360,7,1,0,0,2,11,5,2000,0,0,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0,0.0f,0.0f,0.0f,0.0f,0.0f,0.200000003f,0.0f,0.400000006f,0.0f,0.0f,0.0f,0.0f,0.400000006f,0.400000006f,0.0f,0.200000003f,false,true,0},
    {4400,1,1,0,0,2,6,2,0,0,0,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,false,false,1090},
    {4500,4,2,0,0,2,5,5,6300,6310,13030,0.0f,0.0f,300.0f,0.0f,150.0f,80.0f,3,15.0f,15.0f,15.0f,0.0f,0.0f,0.5f,10.0f,0.25f,10.0f,0.0f,0.0f,9.80000019f,0.200000003f,1.39999998f,0.5f,0.5f,false,true,0},
    {4510,20,2,0,0,2,10,5,8200,8210,15020,0.0f,0.0f,360.0f,0.0f,500.0f,120.0f,7,0.0f,0.0f,0.0f,0.0f,0.0f,1.0f,0.0f,0.5f,0.0f,0.0f,0.0f,0.0f,1.0f,1.0f,0.0f,1.0f,false,true,0},
    {4520,80,2,0,0,2,24,5,11400,11410,23000,0.0f,0.0f,260.0f,0.0f,100.0f,20.0f,3,5.0f,5.0f,5.0f,0.0f,0.0f,1.10000002f,0.0f,0.25f,0.0f,0.0f,0.0f,0.0f,0.300000012f,0.300000012f,0.0f,2.0f,true,false,0},
    {4530,8,1,0,0,2,8,0,14400,14410,28000,160.0f,0.0f,200.0f,0.0f,280.0f,60.0f,2,50.0f,50.0f,50.0f,0.0f,0.0f,0.0500000007f,0.0f,0.200000003f,10.0f,0.0f,0.0f,0.0f,0.800000012f,0.800000012f,0.0f,0.300000012f,false,true,0},
    {5000,5,1,0,12,1,3,2,0,0,0,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,false,false,1400},
    {5010,3,1,0,24,1,3,2,0,0,0,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,false,false,1420},
    {5020,1,1,0,14,1,3,2,0,0,0,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,false,false,1410},
    {5030,3,2,0,48,1,4,2,0,0,0,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,false,false,0},
    {5040,2,1,0,16,1,3,2,0,0,0,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,false,false,570},
    {5050,2,2,0,36,1,4,2,0,0,0,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,false,false,0},
    {5100,40,1,0,0,1,16,5,6400,6410,12000,0.0f,250.0f,0.0f,0.0f,150.0f,90.0f,9,0.0f,0.0f,0.0f,0.0f,0.0f,0.0599999987f,0.0f,0.100000001f,0.0f,0.0f,0.0f,0.0f,0.800000012f,0.800000012f,0.0f,0.5f,false,true,0},
    {5110,40,1,0,0,1,16,5,6500,6510,12010,0.0f,310.0f,0.0f,0.0f,150.0f,120.0f,9,0.0f,0.0f,0.0f,0.0f,0.0f,0.0599999987f,0.0f,0.100000001f,0.0f,0.0f,0.0f,0.0f,1.0f,1.0f,0.0f,0.5f,false,true,0},
    {5210,1,1,0,18,1,3,6,0,0,0,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,false,false,580},
    {5300,21,1,0,12,1,12,1,10000,0,19000,0.0f,0.0f,0.0f,0.0f,150.0f,20.0f,7,0.0f,0.0f,0.0f,0.0f,0.0f,0.300000012f,0.0f,0.1f,0.0f,0.0f,0.0f,0.0f,2.0f,2.0f,0.0f,0.300000012f,false,false,0},
    {5310,3,1,0,28,1,12,1,10100,0,19010,0.0f,280.0f,0.0f,0.0f,150.0f,20.0f,7,0.0f,0.0f,0.0f,0.0f,0.0f,0.200000003f,0.0f,0.1f,0.0f,0.0f,0.0f,0.0f,4.0f,4.0f,0.0f,0.200000003f,false,false,0},
    {5320,6,1,0,18,1,18,0,10200,10210,19020,0.0f,240.0f,0.0f,0.0f,500.0f,20.0f,7,15.0f,15.0f,15.0f,0.0f,0.0f,0.550000012f,10.0f,0.100000001f,0.0f,0.0f,0.0f,0.0f,1.5f,1.5f,0.0f,0.300000012f,false,true,0},
    {5400,5,1,0,12,1,3,2,0,0,0,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,false,false,550},
    {5500,10,1,0,20,1,19,0,9000,0,16000,0.0f,0.0f,0.0f,270.0f,100.0f,30.0f,2,30.0f,30.0f,30.0f,0.0f,0.0f,0.899999976f,30.0f,0.100000001f,10.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,false,false,0},
    {5510,10,1,0,30,1,19,0,9100,0,16100,0.0f,0.0f,0.0f,300.0f,120.0f,60.0f,2,30.0f,30.0f,30.0f,0.0f,0.0f,0.899999976f,30.0f,0.100000001f,10.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,false,false,0},
    {5520,5,2,0,50,1,19,0,9200,0,16200,0.0f,0.0f,0.0f,370.0f,140.0f,120.0f,7,30.0f,30.0f,30.0f,0.0f,0.0f,0.899999976f,30.0f,0.100000001f,10.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,false,false,0},
    {5600,4,1,0,14,1,3,2,0,0,0,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,false,false,1160},
    {5610,2,1,0,24,1,3,2,0,0,0,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,false,false,1170},
    {5700,4,1,0,20,1,3,2,0,0,0,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,false,false,1800},
    {5810,2,2,0,30,1,3,2,0,0,0,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,false,false,0},
    {5900,1,1,0,30,1,15,3,0,0,0,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,false,false,1070},
    {5910,1,1,0,30,1,15,3,0,0,0,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,false,false,1080},
};
// What Karmic Justice answers with; nobody can attune it.
inline constexpr Spell kRetort={5710,0,0,0,0,1,0,1,12010,0,17000,0.0f,300.0f,0.0f,0.0f,500.0f,100.0f,7,0.0f,0.0f,0.0f,0.0f,0.0f,0.100000001f,0.0f,0.1f,0.0f,0.0f,0.0f,0.0f,4.0f,4.0f,0.0f,0.100000001f,false,false,0};
// The rest of a kFlow: count bullets leave every `interval` seconds while the cast goes on. placed: anywhere on the
// ground around the caster; still: the first bullet does not fly; aimed: it turns to the locked target, else it leaves
// where its dummy points, pitch degrees up. record: seconds until it hits the same target again, child_record: of the
// blast. shared: all of the cast have one hit list, handed: their blasts too, linger_handed: and what
// those leave behind (linger).
// after_*: the blow from phase after_from on (1 the blast, 2 what it leaves), 0: the same all the time.
// effect: the SpEffect of whoever it touches, colour: of its FFX, 0xRRGGBB. lure: seconds enemies go to where the first bullet ended.
struct Flow {
    uint32_t spell; uint8_t count; bool placed,still,aimed,shared,handed; float interval,record,pitch,child_record;
    uint32_t linger; float linger_radius,linger_life,linger_record;
    uint8_t after_from; uint32_t after_attack; float after_physical,after_magic,after_fire,after_lightning,after_stamina,after_poise; uint8_t after_level;
    uint32_t effect; float lure; bool linger_handed; uint32_t colour;
};
inline constexpr Flow kFlows[]={
    {3520,1,false,false,false,false,false,0.0f,0.0f,-12.0f,0.0f,0,0.0f,0.0f,0.0f,0,0,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0,0,3.0f,false,0x000000},
    {3730,1,false,false,false,false,false,0.0f,0.0f,25.0f,0.200000003f,0,0.0f,0.0f,0.0f,0,0,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0,1230,0.0f,false,0x000000},
    {4030,2,true,false,false,true,true,0.100000001f,1.5f,0.0f,1.5f,0,0.0f,0.0f,0.0f,0,0,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0,0,0.0f,false,0x000000},
    {4040,3,true,false,false,true,true,0.100000001f,1.5f,0.0f,1.5f,0,0.0f,0.0f,0.0f,0,0,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0,0,0.0f,false,0x000000},
    {4050,1,false,false,true,false,false,0.100000001f,0.0f,0.0f,0.0f,0,0.0f,0.0f,0.0f,0,0,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0,0,0.0f,false,0x000000},
    {4060,1,false,false,false,true,false,0.0350000001f,1.20000005f,0.0f,0.0f,0,0.0f,0.0f,0.0f,0,0,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0,0,0.0f,false,0x000000},
    {4200,1,false,false,false,false,false,0.0f,0.0f,0.0f,0.200000003f,0,0.0f,0.0f,0.0f,0,0,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0,1200,0.0f,false,0xD79EFF},
    {4210,1,false,false,false,false,false,0.0f,0.0f,0.0f,0.200000003f,0,0.0f,0.0f,0.0f,0,0,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0,1210,0.0f,false,0x612461},
    {4220,1,false,false,false,false,false,0.0f,0.0f,0.0f,0.400000006f,0,0.0f,0.0f,0.0f,0,0,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0,1220,0.0f,false,0xBF5521},
    {4360,1,false,true,false,false,false,0.0f,0.0f,0.0f,0.0f,0,0.0f,0.0f,0.0f,0,0,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0,630,0.0f,false,0x000000},
    {4500,1,false,false,true,false,false,0.0f,0.0f,0.0f,2.0f,6340,2.00000003f,2.0f,2.0f,2,13040,0.0f,0.0f,200.0f,0.0f,0.0f,5.0f,2,0,0.0f,false,0x000000},
    {4510,2,true,false,false,true,true,0.100000001f,1.5f,0.0f,1.5f,8220,0.600000024f,2.0f,1.5f,2,15030,0.0f,0.0f,200.0f,0.0f,0.0f,5.0f,2,0,0.0f,true,0x000000},
    {4520,1,false,false,false,true,true,0.0350000001f,1.20000005f,0.0f,1.20000005f,0,0.0f,0.0f,0.0f,1,23010,0.0f,0.0f,200.0f,0.0f,0.0f,5.0f,2,0,0.0f,false,0x000000},
    {5100,1,true,false,false,true,true,0.0350000001f,2.0f,0.0f,2.0f,0,0.0f,0.0f,0.0f,0,0,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0,0,0.0f,false,0x000000},
    {5110,1,true,false,false,true,true,0.0350000001f,2.0f,0.0f,2.0f,0,0.0f,0.0f,0.0f,0,0,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0,0,0.0f,false,0x000000},
};
// Soul masses of a cast: how many at most, how long they wait (s), and the eyes they look with (metres, degrees of
// the whole cone, from the caster's facing). They stand on an arc of kOrbArc radians, radius and height in shares of
// the caster's height kOrbCaster, and look around after kOrbDelay seconds. kOrbMinds: intelligence of the 2nd to 5th.
constexpr uint8_t kMaxOrbs=5;
constexpr float kOrbArc=2.79252672f,kOrbRadius=0.5f,kOrbHeight=0.75f,kOrbDelay=2.0f,kOrbCaster=1.5f;
constexpr uint8_t kOrbMinds[]={15,19,25,31};
struct Orbs { uint32_t spell; uint8_t count; float life,eye; uint8_t wide,high; };
inline constexpr Orbs kOrbTable[]={
    {3040,5,120.0f,10.0f,50,60},
    {3050,5,120.0f,10.0f,50,60},
    {3740,5,120.0f,10.0f,50,60},
};
// EquipParamWeapon catalysts; schools bit 1<<School (enableMagic/enableMiracle/enableSorcery).
// pack_bit: the catalyst's mesh in the catalyst pack wp_a41 (on R_Weapon), kNoMeshBit when its
// source part has no mesh (the Pyromancy Flame).
constexpr uint8_t kCatalystPackGroup = 41, kNoMeshBit = 255;
struct Catalyst { uint32_t id; uint8_t schools; float correct_magic,correct_faith; uint8_t graph,strength,intelligence,faith,pack_bit; };
inline constexpr Catalyst kCatalysts[]={
    {1300000,1,140.0f,0.0f,14,6,10,0,0},
    {1301000,1,140.0f,0.0f,14,6,10,0,1},
    {1302000,1,120.0f,0.0f,14,10,12,0,2},
    {1303000,1,150.0f,0.0f,11,6,24,0,3},
    {1304000,1,0.0f,130.0f,14,4,0,16,4},
    {1305000,1,80.0f,0.0f,15,3,12,0,5},
    {1306000,1,215.0f,0.0f,14,7,32,0,6},
    {1307000,1,100.0f,0.0f,14,12,10,0,7},
    {1308000,1,140.0f,0.0f,14,6,14,0,8},
    {1330000,4,0.0f,0.0f,15,4,0,0,255},
    {1330100,4,5.0999999f,0.0f,15,4,0,0,255},
    {1330200,4,10.0f,0.0f,15,4,0,0,255},
    {1330300,4,15.0f,0.0f,15,4,0,0,255},
    {1330400,4,20.0f,0.0f,15,4,0,0,255},
    {1330500,4,25.0f,0.0f,15,4,0,0,255},
    {1330600,4,31.0f,0.0f,15,4,0,0,255},
    {1330700,4,37.0f,0.0f,15,4,0,0,255},
    {1330800,4,43.0f,0.0f,15,4,0,0,255},
    {1330900,4,49.0f,0.0f,15,4,0,0,255},
    {1331000,4,55.0f,0.0f,15,4,0,0,255},
    {1331100,4,62.0f,0.0f,15,4,0,0,255},
    {1331200,4,69.0f,0.0f,15,4,0,0,255},
    {1331300,4,76.0f,0.0f,15,4,0,0,255},
    {1331400,4,83.0f,0.0f,15,4,0,0,255},
    {1331500,4,90.0f,0.0f,15,4,0,0,255},
    {1332000,4,96.0f,0.0f,15,4,0,0,255},
    {1332100,4,102.0f,0.0f,15,4,0,0,255},
    {1332200,4,108.0f,0.0f,15,4,0,0,255},
    {1332300,4,114.099998f,0.0f,15,4,0,0,255},
    {1332400,4,120.0f,0.0f,15,4,0,0,255},
    {1332500,4,130.0f,0.0f,15,4,0,0,255},
    {1360000,2,0.0f,100.0f,12,4,0,10,9},
    {1361000,2,0.0f,120.0f,12,4,0,14,10},
    {1362000,2,0.0f,65.0f,15,4,0,10,11},
    {1363000,2,0.0f,135.0f,16,4,0,16,12},
    {1365000,2,0.0f,135.0f,16,4,0,14,13},
    {1366000,2,0.0f,140.0f,13,4,0,24,14},
    {1367000,2,110.0f,0.0f,12,4,16,0,15},
};
struct Graph { uint8_t id; float stage[5],grow[5],power[5]; };
constexpr Graph kGraphs[]={
    {11,{1.0f,25.0f,30.0f,45.0f,99.0f},{0.0f,0.0f,40.0f,90.0f,100.0f},{1.0f,1.0f,1.0f,1.0f,1.0f}},
    {12,{1.0f,15.0f,20.0f,50.0f,99.0f},{0.0f,20.0f,45.0f,90.0f,100.0f},{1.0f,1.0f,1.0f,1.0f,1.0f}},
    {13,{1.0f,25.0f,30.0f,50.0f,99.0f},{0.0f,0.0f,40.0f,90.0f,100.0f},{1.0f,1.0f,1.0f,1.0f,1.0f}},
    {14,{1.0f,15.0f,30.0f,50.0f,99.0f},{0.0f,10.0f,70.0f,90.0f,100.0f},{1.0f,1.0f,1.0f,1.0f,1.0f}},
    {15,{1.0f,20.0f,30.0f,50.0f,99.0f},{100.0f,100.0f,100.0f,100.0f,100.0f},{1.0f,1.0f,1.0f,1.0f,1.0f}},
    {16,{1.0f,15.0f,20.0f,50.0f,99.0f},{0.0f,0.0f,10.0f,90.0f,100.0f},{1.0f,1.0f,1.0f,1.0f,1.0f}},
};
// CharaInitParam caster classes: equip_Spell_01 and the catalyst (equip_Subwep_Right).
struct Start { uint32_t cls,spell,catalyst; };
constexpr Start kStarts[]={
    {3006,3000,1300000},
    {3007,4000,1330000},
    {3008,5000,1361000},
};
inline const Spell* spell(uint32_t id) { for(const auto& s:kSpells)if(s.id==id)return &s;return nullptr; }
inline const Flow* flow(uint32_t id) { for(const auto& f:kFlows)if(f.spell==id)return &f;return nullptr; }
inline const Orbs* orbs(uint32_t id) { for(const auto& o:kOrbTable)if(o.spell==id)return &o;return nullptr; }
inline const Catalyst* catalyst(uint32_t id) { for(const auto& c:kCatalysts)if(c.id==id)return &c;return nullptr; }
inline const Graph* graph(uint32_t id) { for(const auto& g:kGraphs)if(g.id==id)return &g;return nullptr; }
inline const CastClip* castClip(uint8_t motion,uint8_t hand) {
    for(const auto& c:kCastClips){if(c.motion==motion && c.hand==hand)return &c;}
    return nullptr;
}
} // namespace ds::gameplay::magic_source
