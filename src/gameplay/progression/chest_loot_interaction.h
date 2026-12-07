#pragma once
#include "chest_lifecycle.h"
#include "gameplay/character/player_items.h"
#include "gameplay/core/player_collision_layers.h"
#include "engine/collision/collision_query.h"

namespace ds::gameplay {
// EnableTreasure belongs to this chest's original MSB part. Its retained
// physics must not occlude its own pickup anchor. This borrowed query changes
// only interaction visibility; movement and every other collision owner remain
// solid. The common player state, floor and distance checks stay in one place.
inline bool canCollectChestAt(const CharacterController& player,const CollisionQuery& query,
                             const CollisionData& data,const PlayerCollisionLayers& layers,
                             const world_source::Chest& chest,int owner,Vec3 anchor) {
    if(!data.data || !data.parts || owner<0 || uint32_t(owner)>=data.part_count)return false;
    const auto* binding=WorldObjectPolicy::object(chest.map,data.parts[owner].name);
    const auto* source=ChestLifecycle::source(chest.map,chest.entity);
    if(!binding || binding->entity!=chest.entity || binding->kind!=world_source::ObjectKind::Chest ||
       !source || source->opened_flag!=chest.opened_flag || source->lot!=chest.lot)return false;
    struct Filter {
        const CollisionData& data;const PlayerCollisionLayers& layers;uint32_t owner;
        static bool accept(uint32_t triangle,void* user) {
            const auto& f=*static_cast<const Filter*>(user);
            return triangle<f.data.triangle_count && f.data.triangles[triangle].part!=f.owner &&
                   f.layers.accepts(triangle);
        }
    } filter{data,layers,uint32_t(owner)};
    EngineWorldCollision interaction;
    return interaction.bind(&query) && interaction.setTriangleFilter(Filter::accept,&filter) &&
           canInteractAt(player,interaction,anchor);
}
}
