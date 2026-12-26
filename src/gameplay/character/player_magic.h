#pragma once
#include "magic_source_tables.h"
#include "character_controller.h"
#include "../combat/projectiles.h"
#include "../progression/character_stats.h"
#include "../../engine/core/finite.h"
#include <algorithm>
#include <cmath>

// Player spells (sorceries, miracles, pyromancies) from the original Magic/Bullet/AtkParam_Pc/SpEffectParam
// rows (magic_source). Data-backed: uses, slots, stat requirements, school, cast clip and its TAE64 cue,
// bullet flight, attack values, Heal's HP. Not settled by data (native code), so chosen here and named:
// - catalystAdjust: the catalyst's spell power, 100 + correctMagic * graph(INT) + correctFaith * graph(FTH)
//   (graph in percent). The implicit base 100 is a HYPOTHESIS: at +0 the Pyromancy Flame has correctMagic 0.
//   The same power scales the HP of the heals whose SpEffectParam row has bAdjustMagicAblity/bAdjustFaithAblity
//   (effect_source::Effect.adjust) and the attack of a weapon buff.
// - a spell without a locked target flies straight; a heal reaches the caster only (no ally radius).
// Kinds (magic_source::Kind): shot, burst and flow are projectiles, self is effect_source, weapon buff is coating_source.
namespace ds::gameplay {

// CalcCorrectGraph piecewise interpolation (stage -> grow, adjPt exponent), as in naturalDefense.
inline float correctGraph(const magic_source::Graph& g, float stat) {
    if(!ds::isFinite(stat))return 0;
    const float x=std::clamp(stat,g.stage[0],g.stage[4]);
    unsigned i=0;
    while(i<3 && x>g.stage[i+1])++i;
    const float width=g.stage[i+1]-g.stage[i];
    if(width<=0)return g.grow[i+1];
    const float delta=x-g.stage[i],power=g.power[i];
    const float t=power>=0?std::pow(delta/width,power):1.f-std::pow((width-delta)/width,-power);
    return g.grow[i]+(g.grow[i+1]-g.grow[i])*t;
}
// Spell power of a catalyst for these stats, percent; 0 when `catalyst` is not one.
inline float catalystAdjust(uint32_t catalyst, const CharacterStats& stats) {
    const auto* c=magic_source::catalyst(catalyst);
    if(!c)return 0;
    const auto* g=magic_source::graph(c->graph);
    if(!g)return 0;
    const float intelligence=correctGraph(*g,float(stats.get(Attribute::Intelligence)));
    const float faith=correctGraph(*g,float(stats.get(Attribute::Faith)));
    return 100.f+c->correct_magic*intelligence/100.f+c->correct_faith*faith/100.f;
}
// 0 to 1 between the two dexterities of the Magic rows: how much earlier a wind-up ends (native 0x3660A0).
inline float castSkill(const CharacterStats& stats) {
    const float over=float(stats.get(Attribute::Dexterity))-magic_source::kSkillFrom;
    return std::clamp(over/float(magic_source::kSkillTo-magic_source::kSkillFrom),0.f,1.f);
}
// Does this catalyst cast spells of this school (magic_source::School)?
bool catalystCasts(uint32_t catalyst, uint8_t school);
bool meetsSpellRequirement(const magic_source::Spell& spell, const CharacterStats& stats);

// Bullet chain of a shot or burst spell at a catalyst's power. Soul Arrow: magic; Fireball/Combustion: a
// carrier whose child Bullet is the fire blast; Force: a static blast at the caster. Every channel goes
// through source_physical and element, like the bullet of a weapon.
ProjectileSpec playerSpellSpec(const magic_source::Spell& spell, float adjust);
// Direction of pellet `index` of `count` in a fan of `fan` degrees between two, centred on `way`: turned about the vertical
// axis (Dark Bead; the native axis of Bullet.shootAngle is not confirmed). One pellet keeps `way`.
inline Vec3 pelletWay(Vec3 way, unsigned index, unsigned count, float fan) {
    if(count<2)return way;
    const float a=(float(index)-float(count-1)*.5f)*fan*float(M_PI)/180.f,c=std::cos(a),s=std::sin(a);
    return Vec3(way.x*c+way.z*s,way.y,-way.x*s+way.z*c);
}

// One cast: the wind-up and the cast clip of the spell's Magic.refType for the catalyst hand (62xx and 64xx left, 63xx and
// 65xx right). The wind-up ends with its clip, or earlier with the caster's skill; the spell is released at the TAE64 cue
// of the cast and flows on until the end of that event, or (kCastClips.release) as long as the button is held, which ends
// with one more clip. A failed cast (no uses, wrong catalyst, stats) plays 6299/6399 and releases nothing. The runtime
// consumes the uses only after the effect happened.
class SpellUse {
public:
    // The clips of one cast pack: two hands of a wind-up, a cast and its end, and the two failed ones.
    static constexpr unsigned kClips = 8;
    void clear() { *this=SpellUse{}; }
    // A converted c0000 clip of kCastClips or kFailedClips. False when it is none, unusable, or there is no room.
    bool configure(const CharacterController::ActionClip& clip);
    bool ready(uint32_t spell, uint8_t hand) const;
    bool holds(uint32_t clip) const { return slotOf(clip)>=0; }
    // Starts the cast (or, with failed=true, the failed cast) of `spell` from `hand` (0 left, 1 right). skill: castSkill.
    bool begin(CharacterController& player, uint32_t spell, uint8_t hand, bool failed, float skill=0);
    // held: the button of the cast is down.
    void update(float dt, CharacterController& player, bool held=false);
    // The spell to release now (once per cast), 0 otherwise.
    uint32_t takeRelease();
    // The spell that flows on after its release, 0 otherwise; the runtime stops it when no use is left.
    uint32_t streaming() const { return active_ && released_ && !pending_ && flows_?spell_:0; }
    void runDry() { flows_=false; }
    // Uses that the volleys of a stream cost beside the one of its release: the first of them is free.
    unsigned owed(unsigned volleys) { const unsigned free=volleys && !paid_?1:0;paid_|=volleys>0;return volleys-free; }
    void cancel() { active_=pending_=released_=failed_=flows_=false; elapsed_=0; spell_=0; stage_=Stage::Wind; }
    bool active() const { return active_; }
    bool failed() const { return failed_; }
    bool winding() const { return active_ && stage_==Stage::Wind && !failed_; }
    uint8_t hand() const { return hand_; }
    uint32_t spell() const { return spell_; }
    int32_t dummy() const { return dummy_; }
    float elapsed() const { return elapsed_; }
private:
    enum class Stage : uint8_t { Wind, Cast, Release };
    int slotOf(uint32_t clip) const;
    bool play(CharacterController& player, uint32_t clip);
    CharacterController::ActionClip clips_[kClips]{};
    uint8_t count_=0;
    const magic_source::CastClip* cast_=nullptr;
    float wind_=0, elapsed_=0; // wind_: seconds of the wind-up
    uint32_t spell_=0;
    int32_t dummy_=0;
    int playing_=0;
    uint8_t hand_=0;
    Stage stage_=Stage::Wind;
    bool active_=false, pending_=false, released_=false, failed_=false, flows_=false, paid_=false;
};
} // namespace ds::gameplay
