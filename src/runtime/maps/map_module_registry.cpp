// The one place that knows which maps have gameplay modules. To give a new map
// its gameplay, add its identity to world_maps::kMaps, implement a MapModule
// and add a case here; the core runtime needs no change.
#include "runtime/map_module.h"
#include "asylum_module.h"
#include "burg_module.h"
#include "firelink_module.h"
#include "gameplay/progression/world_maps.h"
namespace ds::runtime {
void MapModuleSlot::bind(uint32_t map_id) {
    namespace world_maps = ds::gameplay::world_maps;
    reset();
    switch(map_id) {
    case world_maps::Asylum: emplace<AsylumModule>(); break;
    case world_maps::Firelink: emplace<FirelinkModule>(); break;
    case world_maps::Burg: emplace<BurgModule>(); break;
    default: break;
    }
    bound_ = true;
}
} // namespace ds::runtime
