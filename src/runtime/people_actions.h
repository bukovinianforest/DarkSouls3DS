// What an assembled human (gameplay/combat/people_source.h) does besides walking, guarding and striking: it changes the
// weapon of its right hand and casts the spells CharaInitParam gives it. The requests come from its AI script.
#pragma once
#include "runtime/actor_state.h"

namespace ds {
class CollisionQuery;
namespace gameplay { class CharacterController; }
}
namespace ds::runtime {
// token: NPC_ATK_* of the script. False: it has nothing for the request, which then fails.
bool startPersonAction(Actors* A,EnemyAiRuntime& ai,uint32_t token,float lifetime);
// Once a step while an action runs; `able` false interrupts it.
void updatePersonAction(Actors* A,EnemyAiRuntime& ai,const gameplay::CharacterController& player,const CollisionQuery& collision,
                        bool able,float dt);
// Shows the weapon the human holds; `slot` 1 is its second right-hand weapon.
void holdPersonWeapon(Actors* A,Actor& a,uint8_t slot);
} // namespace ds::runtime
