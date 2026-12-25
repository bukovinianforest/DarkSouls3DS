#pragma once
#include <cstdint>
#include "status_source_tables.h"
#include "ailment_source_tables.h"
#include "coating_source_tables.h"
#include "effect_source_tables.h"
#include "../../engine/core/finite.h"

namespace ds::gameplay {
// One finite player-effect owner. Combat admission, inventory and health remain
// with their existing owners. This value contains no borrowed map/actor handles.
class PlayerEffects {
public:
    using Kind = ailment_source::Kind;
    // One build-up: tolerance falls from capacity to 0, then `effect` (its SpEffectParam id) runs.
    struct Ailment {
        uint16_t capacity=0,tolerance=0;
        float carry=0,remaining=0,tick_wait=0; // carry: of the tolerance's recovery
        uint32_t effect=0;
        bool expiring=false; // native duration flag, removed on the next update
    };
    struct Snapshot { Ailment ailments[ailment_source::kKinds]; };
    // source_hp_loss and loss_rate: HP taken by running ailments this step, in source units and in percent of maximum HP.
    // expired: a bit per Kind. source_hp: HP the buff restores (+) or takes (-), in source units; hp_rate: percent.
    struct Step {
        int source_hp_loss=0; float loss_rate=0; uint8_t expired=0;
        bool coating_expired=false,buff_expired=false,light_expired=false,ward_expired=false; int source_hp=0; float hp_rate=0;
        uint32_t floor_effect=0; // the floor's effect builds up now (ailment_source id): the caller passes it to contact()
    };
    // saveCategory=-1: deliberately absent from Snapshot and the save wire.
    struct Coating {
        uint32_t goods=0,weapon=0;
        float remaining=0;
        uint8_t slot=0;
        bool expiring=false;
        float power=1; // the catalyst's spell power (1 for a resin): times the coating's attack
    };
    // One timed effect of a used good or a cast spell (effect_source). Every timed row of slot 0 is spCategory 10001
    // behind useLimitCategory 2: no second one starts while one runs. saveCategory -1: never saved. A row without an
    // end (Chameleon) runs until endDisguise().
    struct Buff {
        uint32_t source=0;
        float remaining=0,tick_wait=0;
        bool expiring=false;
        float power=1;      // of the spell that gave it (Karmic Justice answers with it)
        uint32_t item=0;    // slot 2: the left-hand item it lies on
    };
    enum class Contact : uint8_t { Rejected, Accumulated, Activated };

    // First initialization fills tolerance. Later recomputations retain absolute
    // tolerance, clamped to the new maximum, as the native capacity/setter paths do.
    bool setResistance(Kind kind,unsigned resistance);
    // An enemy's attack or bullet with `effect` (nullptr: Rejected) reached the player. The caller decides status
    // admission and the guard percentage of the hit. A curse that breaks out sets petrified() and does not run.
    Contact contact(const ailment_source::Effect* effect,bool admitted,float source_scale,float guard_percent);
    // Called once per existing controller simulation step (at most 1/60 second).
    // Returned points are native HP units, to be applied by the health owner.
    Step advance(float dt);
    // Once per step after the movement: the floor under the feet (ailment_source::floor), nullptr in the air, on a ladder
    // or on a plain one. Its effect runs once at a time and builds up when its delay is over, wherever the player is by then.
    void stand(const ailment_source::Floor* floor);
    // In deep water: the movement of the class's deep-water row, no run at full stick and no jump.
    bool wading()const{return wade_>0;}
    // Which row moves the player. A disguise walks:
    // the class's row without run, dash and jump (native 0x403710 takes the first such effect of its list; with both, here the disguise).
    // Iron Flesh moves and rolls like an overloaded one.
    enum class Movement : uint8_t { Free, DeepWater, Walk, Iron };
    Movement movement()const {
        const auto* e=activeEffect();
        return e && e->walk?Movement::Walk:e && e->iron?Movement::Iron:wading()?Movement::DeepWater:Movement::Free;
    }
    // Chameleon: enemies neither see nor hear the player while it lasts. The caller ends it with the first step the
    // player's animation does not hold (native 0x362687, holdsDisguise()).
    bool disguised()const{const auto* e=activeEffect();return e && e->state==effect_source::kStateDisguise;}
    bool endDisguise(){if(!disguised())return false;endBuff();return true;}
    // Cast Light: the light at the player's side, beside any buff. Casting it again starts its time anew.
    bool lit()const{return light_.source!=0;}
    const Buff& light()const{return light_;}
    bool has(effect_source::State state)const{const auto* e=activeEffect();return e && e->state==state;}
    // Vow of Silence: neither the player nor anybody within its area casts a sorcery or a pyromancy. Metres, 0: none.
    float silence()const{return has(effect_source::kStateSilence)?activeEffect()->area:0;}
    // Magic Shield: what the left-hand shield keeps off while it lies on it, nullptr otherwise.
    const effect_source::Effect* ward()const{return ward_.source?effect_source::effect(ward_.source):nullptr;}
    // Ends it when the left hand holds something else.
    bool synchronizeWard(uint32_t item){if(!ward_.source || ward_.item==item)return false;ward_={};++buff_serial_;return true;}
    // Karmic Justice (native 0x3BEBB0): blows that follow within 3 s of each other count, and the fifth ends the effect.
    // The power to answer it with, 0 otherwise. Once per step.
    float retort(unsigned blows,float dt);
    // Ends the running effects of the kinds in `kinds` (effect_source::Cure bits, 1 << Kind) and fills their tolerances:
    // goods271 -> Bullet180/181 -> effects3060/3061 and the rows of effect_source.
    void cure(unsigned kinds);
    // A curse broke out: the owner of the health kills the player and the death is a petrified one. Until reset().
    bool petrified()const{return petrified_;}
    void reset(); // accepted death/rest/new-session port lifecycle
    bool canCoat(uint32_t goods,uint32_t weapon,unsigned slot) const;
    bool coat(uint32_t goods,uint32_t weapon,unsigned slot,float power=1);
    bool synchronizeCoating(uint32_t weapon,unsigned slot);
    void clearCoating(){coating_={};}
    // Is this SpEffect among those a good or a spell keeps on the player now?
    bool running(uint32_t effect)const {
        const auto is=[effect](uint32_t source){const auto* e=source?effect_source::effect(source):nullptr;return e && e->effect==effect;};
        return is(buff_.source) || is(light_.source) || is(ward_.source) || (coating_.goods && coating_source::item(coating_.goods)->effect==effect);
    }
    // The effect row of `source` and room for it: a timed one needs a free buff.
    bool canApply(uint32_t source)const;
    // Clears what the row clears and starts its timed part. The instant HP is the health owner's
    // (applySelfEffect). False, unchanged, when canApply refuses. item: what the left hand holds.
    bool apply(uint32_t source,float power=1,uint32_t item=0);
    const Buff& buff()const{return buff_;}
    const effect_source::Effect* activeEffect()const{return buff_.source?effect_source::effect(buff_.source):nullptr;}
    // Changes with every start and end of a buff: the owner of the combat settings applies them again.
    uint32_t buffSerial()const{return buff_serial_;}
    const Coating& coating()const{return coating_;}
    const coating_source::Item* coatingFor(uint32_t weapon,unsigned slot)const {
        return coating_.weapon==weapon && coating_.slot==slot ? coating_source::item(coating_.goods):nullptr;
    }
    const Ailment& ailment(Kind kind)const{return state_.ailments[kind];}
    bool active(Kind kind)const{return state_.ailments[kind].effect!=0;}
    unsigned buildup(Kind kind)const{return unsigned(state_.ailments[kind].capacity-state_.ailments[kind].tolerance);}
    const Snapshot& snapshot() const { return state_; }
    static bool validAilment(const Ailment& a,unsigned kind) {
        constexpr float minimum=-1.f/60.f;
        const auto* effect=a.effect?ailment_source::effect(a.effect):nullptr;
        if(a.tolerance>a.capacity || !ds::isFinite(a.carry) || a.carry<0 || a.carry>=1 ||
           !ds::isFinite(a.remaining) || !ds::isFinite(a.tick_wait))return false;
        if(!a.capacity && (a.carry || a.effect))return false;
        if(!a.effect)return !a.remaining && !a.tick_wait && !a.expiring;
        return effect && effect->kind==kind && kind!=ailment_source::kCurse && a.remaining>=minimum && a.remaining<=effect->duration &&
               a.tick_wait>=minimum && a.tick_wait<=effect->interval && (!a.expiring || a.remaining<=0);
    }
    static bool valid(const Snapshot& s) {
        for(unsigned k=0;k<ailment_source::kKinds;++k)if(!validAilment(s.ailments[k],k))return false;
        return true;
    }
    // Nothing runs and nothing is built up.
    static bool clean(const Snapshot& s) {
        for(const auto& a:s.ailments)if(a.effect || a.tolerance!=a.capacity)return false;
        return true;
    }
    bool restore(const Snapshot& state); // validate fully before mutation
private:
    Snapshot state_{};
    bool petrified_=false;
    void endBuff(){if(buff_.source){buff_={};karma_=0;karma_left_=0;++buff_serial_;}}
    Coating coating_{};
    Buff buff_{},light_{},ward_{};
    float karma_left_=0;
    unsigned karma_=0;
    uint32_t buff_serial_=0;
    uint32_t floor_effect_=0; // not saved
    float floor_wait_=0,wade_=0;
    bool floor_expiring_=false;
};
// The native build-up and duration rules of one ailment, the same for the player and an enemy. A curse only fills the
// tolerance again and reports Activated.
PlayerEffects::Contact buildUpAilment(PlayerEffects::Ailment&,const ailment_source::Effect&,float source_scale,float guard_percent);
void advanceAilment(PlayerEffects::Ailment&,unsigned kind,float dt,PlayerEffects::Step*);
} // namespace ds::gameplay
