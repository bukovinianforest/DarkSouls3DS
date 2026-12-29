// What this port does with each EMEVD instruction kind (category[index]) of the original's map scripts. An event that
// needs a kind missing here is not run at all (event_vm.h) and is listed by the runtime and by tools/roadmap.
#pragma once
#include <cstdint>
namespace ds::gameplay::events {
enum class Support : uint8_t {
    None,      // unknown or not ported yet
    Machine,   // the interpreter itself: conditions on flags and time, skips, waits, flags, event starts
    Test,      // a condition the runtime answers
    Act,       // an action the runtime performs
    Silent,    // nothing to do in an offline single-player port
    Gap,       // something the player of the original notices is left out; the event runs and the gap is reported
};
constexpr uint32_t kind(uint32_t category,uint32_t index) { return category*100+index; }
constexpr Support support(uint32_t category,uint32_t index) {
    switch(kind(category,index)) {
    // Interpreter
    case kind(0,0):                                                            // state of another condition group
    case kind(1,0):case kind(1,1):                                             // seconds, frames
    case kind(3,0):case kind(3,1):case kind(3,10):                             // flag, flag range, count of flags
    case kind(3,6):                                                            // multiplayer state
    case kind(1000,1):case kind(1000,2):case kind(1000,3):case kind(1000,4):case kind(1000,5):case kind(1000,6):
    case kind(1000,7):case kind(1000,8):
    case kind(1001,0):case kind(1001,1):case kind(1001,2):                     // wait: seconds, frames, random seconds
    case kind(1003,1):case kind(1003,2):case kind(1003,3):case kind(1003,4):case kind(1003,5):case kind(1003,6):
    case kind(1003,7):                                                         // skip in or outside a map
    case kind(2000,0):case kind(2003,2):case kind(2003,8):case kind(2003,17):case kind(2003,22):
        return Support::Machine;
    // Conditions
    case kind(3,2):case kind(3,3):case kind(3,7):                              // region, distance, all players in a region
    case kind(3,4):                                                            // player holds an item
    case kind(3,5):case kind(3,18):case kind(3,19):                            // action button, the one of a boss's fog wall
    case kind(3,8):case kind(3,11):                                            // current map, world tendency (0 offline)
    case kind(4,0):case kind(4,1):case kind(4,2):case kind(4,14):              // dead, attacked, hp ratio, hp
    case kind(4,3):case kind(4,7):case kind(4,13):                             // human or hollow, backread, player level
    case kind(4,5):                                                            // an effect on an enemy
    case kind(4,9):                                                            // AI state: calm or fighting
    case kind(4,6):case kind(4,8):                                             // health of a boss's part, state of its clip
    case kind(5,0):case kind(5,1):case kind(5,2):                              // object destroyed, struck, ObjAct performed
    case kind(3,12):case kind(4,11):case kind(4,12):                           // number kept in flags, the player's class, covenant
    case kind(3,14):case kind(3,15):                                           // something was left in a region, and what it was
    case kind(3,21):                                                           // the added chapters are owned
    case kind(3,24):                                                           // how many white phantoms are here
    case kind(4,4):case kind(4,10):                                            // whom it fights, the player's Skull Lantern
    case kind(11,2):                                                           // the map collision the player stands on
        return Support::Test;
    // Actions
    case kind(1005,1):case kind(1005,2):                                       // skip or return by an object's destruction
    case kind(2002,4):case kind(2002,5):case kind(2003,23):                    // the player's place after a cutscene, respawn point
    case kind(2003,1):case kind(2003,18):case kind(2003,46):                                      // animation
    case kind(2003,24):case kind(2003,35):                                     // take an item from the player, move remains
    case kind(2003,25):case kind(2009,4):                                      // summon sign, a boss's health for the phantoms
    case kind(2003,4):case kind(2003,36):                                      // give the player an item lot
    case kind(2003,33):case kind(2003,34):                                     // the crow's nest: the next trade, what it brought
    case kind(2003,11):case kind(2003,12):case kind(2010,3):                   // boss: health bar, reward, music
    case kind(2003,3):                                                         // spawner on or off
    case kind(2004,6):case kind(2004,22):case kind(2004,27):                   // boss: ordered clip, breakable part, hit volumes
    case kind(2004,23):case kind(2004,25):                                     // health and arrow damage of a breakable part
    case kind(2004,37):case kind(2004,39):                                     // drops that a character must leave, its clips
    case kind(2005,4):                                                         // treasure on or off
    case kind(2004,1):case kind(2004,4):case kind(2004,5):                     // AI, kill, presence
    case kind(2004,2):case kind(2004,44):                                      // side, side and leave the standby clip
    case kind(2004,9):case kind(2004,10):case kind(2004,31):                   // standby clip, gravity, collision
    case kind(2004,15):case kind(2004,19):                                     // invincible, another AI
    case kind(2003,31):case kind(2003,32):case kind(2004,38):                  // number kept in flags, covenant left
    case kind(2004,13):case kind(2004,14):case kind(2004,16):                  // nest, face, forget targets
    case kind(2004,3):case kind(2004,40):case kind(2004,41):case kind(2004,42):// move
    case kind(2004,43):                                                        // reset animation
    case kind(2004,8):case kind(2004,21):                                      // effect of an enemy on or off
    case kind(2004,17):case kind(2004,20):case kind(2004,26):                  // AI request, new AI decision, optional model part
    case kind(2004,18):                                                        // the place its AI knows as POINT_EVENT
    case kind(2004,32):                                                        // AI request with the number of flags that are on
    case kind(2004,12):case kind(2004,33):                                     // cannot be killed, who else takes its damage
    case kind(2005,5):case kind(2005,11):                                      // perform an ObjAct, object to a character
    case kind(2005,1):case kind(2005,2):case kind(2005,3):case kind(2005,8):   // destroy, restore, presence, destroyed
    case kind(2005,6):case kind(2005,14):                                      // ObjAct on and off
    case kind(2005,7):                                                         // end pose of a clip
    case kind(2005,9):case kind(2005,12):                                      // an object that hurts, until it is taken away
    case kind(2003,5):                                                         // a shot nobody fires
    case kind(2006,1):case kind(2006,2):                                       // fog walls and other placed effects
    case kind(2006,4):case kind(2006,5):                                       // effect on an object's dummy
    case kind(2007,1):case kind(2007,3):case kind(2007,4):case kind(2010,2):    // message, sound
    case kind(2009,0):                                                         // ladder
    case kind(2011,1):case kind(2012,1):                                       // map collision, map piece
    case kind(2003,19):                                                        // the light of the map's second set
    case kind(2002,3):case kind(2003,21):                                      // cutscene that leaves the player in place, the end of the story
        return Support::Act;
    // Nothing to do
    case kind(1000,9):                                                         // network approval
    case kind(2000,2):case kind(2000,5):                                       // network sync, save request (the port saves itself)
    case kind(2003,16):case kind(2003,28):                                     // multiplayer event, achievement
    case kind(2008,3):case kind(2008,4):                                       // camera slot
    case kind(2003,47):case kind(2003,49):                                     // summon sign removal
    case kind(2004,28):case kind(2004,34):case kind(2004,45):case kind(2004,46): // network authority and rate, statue registration, sin
    case kind(2004,29):case kind(2004,35):                                     // backread: actors here stay loaded
    case kind(2004,30):                                                        // health bar switch
    case kind(2004,7):                                                         // the owner of such shots
    case kind(2005,10):case kind(2005,13):                                     // statues of dead players, object invulnerability
    case kind(2009,3):case kind(2009,6):                                       // bonfires (world_bonfires.h), notice of a boss fight
        return Support::Silent;
    // Presentation and details still missing
    case kind(2006,3):                                                         // short effects
    case kind(2003,13):                                                        // navigation mesh attribute
    case kind(2004,24):                                                        // effects of a hit part
    case kind(2004,48):                                                        // a character fades away before its script hides it
        return Support::Gap;
    default:return Support::None;
    }
}
} // namespace ds::gameplay::events
