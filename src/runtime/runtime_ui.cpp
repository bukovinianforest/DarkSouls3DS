#include "game_runtime.h"
#include "source_boss.h"
#include "visuals/projectile_proxy.h"
namespace ds::runtime {
using namespace ds::app;
void GameRuntime::updateUi(Frame& frame_state) {
    if (ui_active) {
        const uint64_t ui_t0 = ticks();
        ds::ui::PlayerVitals vitals;
        vitals.health = player.health();
        vitals.health_max = player.maxHealth();
        vitals.stamina_max = player.maxStamina();
        vitals.souls = persistent_.progression.souls();
        vitals.humanity = persistent_.progression.humanity();
        vitals.form_supported=true;vitals.human=persistent_.progression.human();
        vitals.stamina = player.stamina();
        vitals.state = player.state();
        vitals.action_clip = player.actionClipId();
        vitals.guarding = player.guarding();
        vitals.locked_on = lock.locked();
        vitals.context_hint = gameplayContextPrompt(map_.actors, player, persistent_.progression, map_.oscar_controller.awaitingChoice(),
                                                    map_.starting_treasure_pos);
        if(map_.firelink_npc_hint>=0 || map_.solaire_hint)vitals.context_hint="B: Talk";
        if(map_.merchant_hint || map_.talk_hint)vitals.context_hint="B: Talk";
        if(map_.parish_gate.hint || map_.side_gate.hint || map_.parish_bell.hint)vitals.context_hint="B: Pull lever";
        if(map_.source_object_hint)vitals.context_hint="B: Kick ladder";
        if(map_.chest_loot_hint>=0)vitals.context_hint="B: Pick up item";
        if(map_.firelink_treasure_hint>=0 || map_.burg_treasure_hint>=0 || map_.breakable_treasure_hint>=0)vitals.context_hint="B: Pick up item";
        if(map_.script_hint)vitals.context_hint=map_.script_hint;
        if (recovery_hint) vitals.context_hint = "B: Retrieve bloodstain";
        if(map_.crow_nest_hint)vitals.context_hint=map_.crow_nest.busy()?"B: Get up":"B: Curl up like a ball";
        vitals.location = map_.scene.data().info->map_id;
        ds::ui::PlayerStatusSnapshot player_status = ds::ui::playerStatus(vitals);
        // The same scripted-camera rule as the input barrier (handleInput): the dashboard's hand
        // swap buttons are refused while one owns the view.
        player_status.cutscene=map_.cameras.active() && map_.cameras.active()!=map_.bow_camera;
        const auto& effects=persistent_.player_.effects();
        for(unsigned k=0;k<ailment_source::kKinds;++k) {
            const auto& a=effects.ailment(ailment_source::Kind(k));
            const int32_t built=int32_t(effects.buildup(ailment_source::Kind(k))),most=player_status.ailment_buildup.value;
            if(a.effect)player_status.ailments_active|=uint8_t(1u<<k);
            if(built>0 && (!most || int64_t(built)*player_status.ailment_buildup.max>int64_t(most)*a.capacity)) {
                player_status.ailment_buildup={built,int32_t(a.capacity),true};player_status.ailment_kind=uint8_t(k);
            }
        }
        std::snprintf(player_status.character_name,sizeof(player_status.character_name),"%s",persistent_.progression.characterName());
        player_status.level={int32_t(persistent_.progression.stats().level),int32_t(creation_source::maxLevel(persistent_.progression.sourceClass())),true};
        ui.setPlayerStatus(player_status);
        ui.setLevelUp(ds::ui::levelUpPreview(map_.bonfire_menu.leveling(),persistent_.progression,
            persistent_.player_.hands().mode()==HumanoidWeaponMode::RightTwoHand,player.health()));
        ds::ui::InventorySnapshot inventory;
        ds::ui::inventoryFromProgression(persistent_.progression, &inventory);
        ui.setInventory(inventory);
        auto equipment=ds::ui::equipmentFromProgression(persistent_.progression);
        equipment.two_hands=persistent_.player_.hands().mode()==HumanoidWeaponMode::RightTwoHand;
        equipment.can_two_hand=twoHandStance(supportedEquipment(persistent_.progression.weapon()));
        const auto& um=ui.model();
        ProgressionState preview=persistent_.progression;const ProgressionState* proposed=nullptr;
        if(um.screen==ds::ui::UiScreen::Equipment && um.popup==ds::ui::PopupKind::EquipPicker && um.popup_cursor<um.popup_count) {
            const auto& choice=um.popup_entries[um.popup_cursor];
            if(choice.slot<10 && !choice.quick && (choice.kind==ds::ui::CommandKind::Pick || choice.kind==ds::ui::CommandKind::Remove) &&
               preview.equip(EquipmentSlot(choice.slot),choice.kind==ds::ui::CommandKind::Remove?0:choice.item.id))proposed=&preview;
            if(choice.kind==ds::ui::CommandKind::Activate && preview.activateHand(choice.slot>=2,choice.slot%2))proposed=&preview;
        }
        ds::ui::equipmentDetails(&equipment,persistent_.progression,proposed,persistent_.player_.hands().mode()==HumanoidWeaponMode::RightTwoHand,player.health(),um.screen==ds::ui::UiScreen::Equipment?um.equip_cursor:-1);
        if(um.screen==ds::ui::UiScreen::Equipment && um.equip_cursor>=0 && um.equip_cursor<8) {
            auto item=equipment.slots[um.equip_cursor].item;
            if(um.popup==ds::ui::PopupKind::EquipPicker && um.popup_cursor<um.popup_count)item=um.popup_entries[um.popup_cursor].item;
            if(item.space==ds::ui::ItemSpace::Weapon) {
                if(const auto* source=supportedEquipment(item.id)) {
                    const auto& stats=persistent_.progression.stats();
                    const auto* launcher=rangedWeapon(item.id);
                    const bool two=heldBow(item.id) || (twoHandStance(source) && persistent_.player_.hands().mode()==HumanoidWeaponMode::RightTwoHand);
                    const bool met=meetsRequirements(*source,stats,two);
                    const auto modifiers=attackModifiers(persistent_.progression,player.health()/player.maxHealth(),item.id);
                    const float ar=source->left?source->physical:launcher?equippedKnightArrow(item.id,persistent_.progression.ammo(launcher->ammo),stats,modifiers,two).total():
                        equippedKnightAttack(item.id,equippedKnightAttackClip(item.id,false,0,false,two),stats,two,0,modifiers).total();
                    std::snprintf(equipment.details[2],sizeof(equipment.details[2]),"AR %.1f STR %u DEX %u%s Wt %.1f Dur %u/%u",ar,source->required_strength,source->required_dexterity,met?"":" !",source->weight,
                        unsigned(persistent_.progression.wear(ItemKind::Weapon,item.id).points),unsigned(durability::max(durability::Kind::Weapon,item.id)));
                }
            } else if(item.space==ds::ui::ItemSpace::Armor && durability::max(durability::Kind::Armour,item.id)) {
                auto& line=equipment.details[0];const size_t used=std::strlen(line);
                std::snprintf(line+used,sizeof(line)-used," Dur %u/%u",unsigned(persistent_.progression.wear(ItemKind::Protector,item.id).points),
                    unsigned(durability::max(durability::Kind::Armour,item.id)));
            }
        }
        ui.setEquipment(equipment);
        ds::ui::HudState hud{};
        hud.precision_aim=bow_aim.active() && !looking_;
        hud.hp = player_status.hp;
        hud.stamina = player_status.stamina;
        for(unsigned i=0;i<ProjectilePool::kCapacity && hud.projectile_count<ds::ui::HudState::kProjectiles;++i) {
            const auto& s=map_.actors.projectiles.shots()[i];if(!s.active || visuals::projectileGlows(s))continue;
            const Vec3 delta=s.position-frame_state.eye;const float distance=length(delta);
            SurfaceHit wall;int x0,y0,x1,y1;
            if(distance<0.1f||!ds::ui::projectToTopScreen(frame_state.camera_view,frame_state.view_fov,s.position,&x1,&y1)||
               !ds::ui::projectToTopScreen(frame_state.camera_view,frame_state.view_fov,s.position-s.direction*0.35f,&x0,&y0))continue;
            if(!gameplayCollision().raycast(frame_state.eye,delta*(1.0f/distance),distance-0.03f,&wall))
                hud.projectiles[hud.projectile_count++]={int16_t(x0),int16_t(y0),int16_t(x1),int16_t(y1)};
        }
        const bool world_treasures=map_.surfaces_ready && map_.surfaces.treasuresReady();
        if (!world_treasures && persistent_.progression.recoveryOnCurrentMap()) {
            const Vec3 point = persistent_.progression.recovery().position + Vec3(0,0.15f,0);
            const Vec3 ray = point - frame_state.eye;
            const float distance = length(ray);
            SurfaceHit wall;
            int x = 0, y = 0;
            hud.recovery_visible = distance < 40.0f && distance > 0.01f &&
                !gameplayCollision().raycast(frame_state.eye, ray * (1.0f / distance), distance - 0.08f, &wall) &&
                ds::ui::projectToTopScreen(frame_state.camera_view, frame_state.view_fov, point, &x, &y);
            hud.recovery_x = int16_t(x); hud.recovery_y = int16_t(y);
        }
        // Compatibility fallback is retained until the replacement texture and
        // fixed GPU pool are ready. Interaction prompts have independent owners.
        float nearest_drop = 40.0f;
        auto pickupMarker = [&](Vec3 point) {
            const Vec3 ray = point-frame_state.eye;
            const float distance = length(ray);
            SurfaceHit wall;
            int x = 0, y = 0;
            if (distance <= 0.01f || distance >= nearest_drop ||
                gameplayCollision().raycast(frame_state.eye,ray*(1.0f/distance),distance-0.08f,&wall) ||
                !ds::ui::projectToTopScreen(frame_state.camera_view,frame_state.view_fov,point,&x,&y)) return;
            nearest_drop = distance; hud.loot_visible = true;
            hud.loot_x = int16_t(x); hud.loot_y = int16_t(y);
        };
        if(!world_treasures)for(const auto& a:visuals::treasure_source::kAnchors) {
            if(a.map!=persistent_.progression.currentMap() || persistent_.progression.flag(a.flag) ||
               (a.opened_flag && !persistent_.progression.flag(a.opened_flag)))continue;
            if(a.lot==kStartingTreasureLot && !(map_.actors.starting_cell_corpse && map_.actors.world.visible(map_.actors.starting_cell_corpse)))continue;
            pickupMarker(vec3(a.position));
        }
        for (uint8_t i=0;i<persistent_.progression.enemyLootCount();++i)
            if(persistent_.progression.enemyLootOnCurrentMap(i) &&
               (!world_treasures || !visuals::treasureLotSupported(persistent_.progression.enemyLoot(i)->lot)))
                pickupMarker(persistent_.progression.enemyLoot(i)->position + Vec3(0,0.18f,0));
        int lock_x = 0, lock_y = 0;
        hud.lock_on = lock.locked() && ds::ui::projectToTopScreen(frame_state.camera_view, frame_state.view_fov,
                                                                  lock.targetPoint(), &lock_x, &lock_y);
        hud.lock_x = static_cast<int16_t>(lock_x);
        hud.lock_y = static_cast<int16_t>(lock_y);
        unsigned health_rays=0;
        for(unsigned pass=0;pass<2 && hud.enemy_count<ds::ui::HudState::kMaxEnemyBars;++pass) {
            for(int i=0;i<map_.actors.actor_count && hud.enemy_count<ds::ui::HudState::kMaxEnemyBars;++i) {
                const Actor& a=map_.actors.actors[i];
                const bool selected=lock.locked()&&lock.target()==i;
                if((pass==0)!=selected || (!selected&&!a.health_feedback.visible()) ||
                   a.combat<0 || a.entity_id<=0 || !map_.actors.world.visible(a.ch))continue;
                const Vec3 point=actorGround(&map_.actors,i)+Vec3(0,2.05f,0);
                const Vec3 delta=point-frame_state.eye;const float distance=length(delta);
                int x,y;SurfaceHit wall;
                if(distance<0.1f||distance>15.0f||
                   !ds::ui::projectToTopScreen(frame_state.camera_view,frame_state.view_fov,point,&x,&y)||
                   x<22||x>377||y<50||y>224||health_rays>=6)continue;
                ++health_rays;
                if(gameplayCollision().raycast(frame_state.eye,delta*(1.0f/distance),distance-0.08f,&wall))continue;
                auto& bar=hud.enemies[hud.enemy_count++];
                bar.entity=uint32_t(a.entity_id);bar.locked=selected;
                bar.hp={int32_t(std::ceil(std::fmax(0.0f,a.health))),int32_t(std::ceil(a.max_health)),true};
                bar.trail=int32_t(std::ceil(a.health_feedback.visible()?a.health_feedback.trail():std::fmax(0.0f,a.health)));
                bar.damage=int32_t(std::ceil(a.health_feedback.damage()));
                bar.x=int16_t(x);bar.y=int16_t(y);
            }
        }
        ds::ui::setBossBar(&hud, map_.actors.asylum_boss_controller.healthBarVisible() &&
                                       map_.asylum_events.bossHudVisible(),
                           "Asylum Demon", map_.actors.asylum_boss_controller.hp(),
                           map_.actors.asylum_boss_controller.maxHp());
        hud.boss_trail=int32_t(std::ceil(map_.actors.boss_health_feedback.visible()?map_.actors.boss_health_feedback.trail():
                                       map_.actors.asylum_boss_controller.hp()));
        hud.boss_damage=int32_t(std::ceil(map_.actors.boss_health_feedback.damage()));
        if(map_.actors.taurus_boss.active()) {
            ds::ui::setBossBar(&hud,map_.actors.taurus_hud,"Taurus Demon",map_.actors.taurus_controller.hp(),map_.actors.taurus_controller.maxHp());
            hud.boss_trail=int32_t(std::ceil(map_.actors.taurus_health_feedback.visible()?map_.actors.taurus_health_feedback.trail():map_.actors.taurus_controller.hp()));
            hud.boss_damage=int32_t(std::ceil(map_.actors.taurus_health_feedback.damage()));
        }
        // Bell Gargoyles: EnableBossHealthBar per Gargoyle (slots 0 and 1, name 5350).
        for(unsigned g=0;g<2;++g) {
            const auto& b=map_.actors.gargoyles[g];
            if(!b.boss.active() || !map_.actors.gargoyle_encounter.bar(g) || b.dead)continue;
            const int32_t trail=int32_t(std::ceil(b.health.visible()?b.health.trail():b.controller.hp()));
            const int32_t damage=int32_t(std::ceil(b.health.damage()));
            if(g==0 || !hud.boss_visible) {
                ds::ui::setBossBar(&hud,true,"Bell Gargoyle",b.controller.hp(),b.controller.maxHp());
                hud.boss_trail=trail;hud.boss_damage=damage;
            } else {
                ds::ui::setSecondBossBar(&hud,true,"Bell Gargoyle",b.controller.hp(),b.controller.maxHp());
                hud.boss2_trail=trail;hud.boss2_damage=damage;
            }
        }
        for(int i=0;i<map_.actors.boss_count;++i) {
            const auto& b=map_.actors.bosses[i];
            if(b.bar<0 || !b.placed() || (b.dead && !b.present))continue;   // the fallen one of a pair is taken away
            const int32_t trail=int32_t(std::ceil(b.health.visible()?b.health.trail():b.controller.hp()));
            const int32_t damage=int32_t(std::ceil(b.health.damage()));
            if(!hud.boss_visible) {
                ds::ui::setBossBar(&hud,true,b.title,b.controller.hp(),b.controller.maxHp());
                hud.boss_trail=trail;hud.boss_damage=damage;
            } else {
                ds::ui::setSecondBossBar(&hud,true,b.title,b.controller.hp(),b.controller.maxHp());
                hud.boss2_trail=trail;hud.boss2_damage=damage;
            }
        }
        ui.setHud(hud);
        frame_state.ui_update_ms += msSince(ui_t0);
    }

}
}
