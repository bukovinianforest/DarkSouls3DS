// EzstateAIRequest (EMEVD 2004[06]): the clip a character plays for each command. Source: chr/enemyCommon.esd, machine
// 0, which every enemy without its own chr ESD runs. The converter keeps the clips of a boss's commands
// (REQUEST_CLIPS in tools/asset_converter/dsconv/gameplay/map_encounters.py): both lists change together.
#pragma once
#include <cstdint>
namespace ds::gameplay::events {
struct BossRequest { uint16_t command,clip; };
constexpr BossRequest kBossRequests[]={
    {90,1620},{1000,8000},{1001,8000},{1002,8010},{1003,8020},{1004,8030},{1005,8040},{1006,8050},{1007,8060},
    {1100,3400},{1200,2200},{1300,7000},{1301,7002},{1303,7001},{1304,7006}};
// 0: no clip known for the command.
constexpr uint32_t bossRequestClip(int32_t command) {
    for(const auto& r:kBossRequests)if(r.command==command)return r.clip;
    return 0;
}
// What a boss brought down goes through, states 75-82 of that machine. A clip not listed ends in the idle one.
struct BossPose {
    uint16_t clip,next;     // `next`: the clip that follows it by itself, 0: none
    uint16_t message;       // sent to the event scripts (4[08]) as the clip begins, 0: none
    uint16_t death;         // the clip it dies in here
    uint16_t after[2];      // the poses a request takes it from, 0: any
    bool loops;             // until a request
    bool falls;             // without a floor under it, it goes on to kBossFall
};
constexpr uint32_t kBossFall=7005;   // off the edge of its place: this clip's end is its death
constexpr BossPose kBossPoses[]={
    {7000,7007,1201,2200,{0,0},false,false},{7007,0,1204,2200,{0,0},true,false},{7001,0,1202,2200,{7007,0},false,false},
    {7002,7003,1203,7004,{7000,7007},false,true},{7003,0,0,7004,{0,0},true,false},{7006,0,1200,2200,{7003,0},false,false}};
constexpr const BossPose* bossPose(uint32_t clip) {
    for(const auto& p:kBossPoses)if(p.clip==clip)return &p;
    return nullptr;
}
// Whether a request for `clip` is heard by a boss that plays `now`.
constexpr bool bossHears(uint32_t clip,uint32_t now) {
    const BossPose* p=bossPose(clip);
    return !p || !p->after[0] || p->after[0]==now || (p->after[1] && p->after[1]==now);
}
// An ordinary enemy on its knees, states 119-122 of that machine (the giants of Sen's Fortress and Anor Londo after their
// triple blow): it rests in `kKneel` until the second request. A heavy blow plays `kKneelStruck` and leaves it there.
constexpr int32_t kKneelRequest=1500,kRiseRequest=1501,kKneelMessage=1400;
constexpr uint32_t kKneel=7000,kKneelStruck=7001,kKneelDeath=7002,kRise=7003;
} // namespace ds::gameplay::events
