#include "persistent_session.h"
#include "gameplay/character/player_appearance.h"
#include "gameplay/combat/equipment_combat.h"
#include "app/game_app.h"
#include "gameplay/testing/taurus_input_test.h"
#include "gameplay/testing/female_merchant_input_test.h"
#include "app/app_platform.h"
#include "gameplay/progression/oscar_controller.h"
#include "gameplay/progression/world_maps.h"
#include <cstdio>
#include <initializer_list>
namespace ds::runtime {
using namespace ds::app;
bool PersistentSession::prepare(GameApp& app) {
    auto& cfg=app.config();auto& renderer=app.graphics();const auto title_action=app.titleAction();
    if (prepared_) return true;
    bool created=false;
    {
    progression_save_enabled= !cfg.dev_start_cell && !cfg.dev_boss_arena &&
                                          !cfg.dev_cutscene && !cfg.dev_cutscene_actor &&
                                          !cfg.dev_opening && !cfg.dev_ai_autoplay &&
                                          (!cfg.has_start || (cfg.game && !cfg.title_screen && !cfg.bench &&
                                           (((BurgInputTest::combatFixture(cfg.dev_burg_input) || BurgInputTest::movesetFixture(cfg.dev_burg_input) || BurgInputTest::humanityFixture(cfg.dev_burg_input) || BurgInputTest::equipmentFixture(cfg.dev_burg_input) || BurgInputTest::worldInteractionFixture(cfg.dev_burg_input)) && BurgInputTest::isolated(cfg.data_root,cfg.save_dir)) ||
                                            TaurusInputTest::fixtureSaves(unsigned(cfg.dev_burg_input),cfg.data_root,cfg.save_dir) ||
                                            BurgCombatTest::optionalFixtureSaves(unsigned(cfg.dev_burg_input),cfg.data_root,cfg.save_dir) ||
                                            FemaleMerchantInputTest::fixture(cfg.dev_firelink_input,cfg.data_root,cfg.save_dir) ||
                                            CrowReturnInput::fixture(cfg.dev_crow_input,cfg.data_root,cfg.save_dir))));
    save_migration= SaveMigration::NewGame;
    progression_save_loaded= false;
    if (progression_save_enabled) {
        const bool valid_path=asylumSavePath(cfg.data_root,cfg.save_dir,progression_save_path,sizeof(progression_save_path));
        if(title_action==ds::ui::TitleAction::NewGame){
            ProgressionState candidate;
            if(!valid_path || !buildCreatedCharacter(app.characterDraft(),uint32_t(osGetTime()),&candidate)){
                fatalScreen(&renderer,true,cfg,"New Game cancelled.","Invalid character draft; old progress preserved.");return false;
            }
            // Preview has released its actor before this preflight. Validate each map-local
            // avatar without keeping multiple models resident or touching the active save.
            char appearance[40];
            if(!playerAppearanceFile(appearance,sizeof(appearance),candidate.hair(),candidate.face()))return false;
            for(const char* map:{"m18_01_00_00","m10_02_00_00","m10_01_00_00"}) {
                char path[256];std::snprintf(path,sizeof(path),"%s/maps/%s/chars/c0000/%s.dsa",cfg.data_root,map,
                    appearance);
                CharacterData data;const auto result=loadCharacter(path,&data);
                bool outfit_ready=true;
                const uint64_t mask=equipmentDisplayMask(candidate);uint64_t available=0;
                for(unsigned i=0;i<data.material_count;++i)if(data.materials[i].reserved && data.materials[i].reserved<=64)available|=1ull<<(data.materials[i].reserved-1);
                outfit_ready=(available&(mask&~(1ull<<31)))==(mask&~(1ull<<31));
                const uint32_t validated_bytes=data.size;freeCharacter(&data);
                logf("creation asset preflight: map=%s result=%s validated=%lu retained=%lu",
                     map,loadErrorString(result),(unsigned long)validated_bytes,(unsigned long)data.size);
                if(result!=LoadError::None || !outfit_ready){fatalScreen(&renderer,true,cfg,"New Game cancelled.","Required character assets failed validation.");return false;}
            }
            save_data={};save_data.progression=candidate.snapshot();
            if(!commitCreatedSave(progression_save_path,save_data)){
                fatalScreen(&renderer,true,cfg,"New Game cancelled.","Save creation failed; old progress preserved.");return false;
            }
            progression=candidate;created=true;
            logf("creation committed name=%s class=%u hair=%u face=%u gift=%u snapshot=%u codec=%u",candidate.characterName(),unsigned(candidate.sourceClass()),unsigned(candidate.hair()),unsigned(candidate.face()),unsigned(app.characterDraft().gift_row),unsigned(candidate.snapshot().version),unsigned(AsylumSaveCodec::kVersion));
            save_migration=SaveMigration::NewGame;
        }else save_migration=valid_path
            ? prepareAsylumSave(cfg.data_root,progression_save_path,&save_data,!cfg.save_dir[0]) : SaveMigration::IoError;
        if (save_migration == SaveMigration::Existing || save_migration == SaveMigration::Migrated ||
            save_migration == SaveMigration::Recovered)
            progression_save_loaded = progression.restore(save_data.progression);
        else if (save_migration != SaveMigration::NewGame) progression_save_enabled = false;
        if(title_action==ds::ui::TitleAction::Continue && !progression_save_loaded){
            fatalScreen(&renderer,true,cfg,"Continue cancelled.","Save changed or failed validation; no new game was started.");
            return false;
        }
    }
    if (!progression_save_loaded && !created) progression.newGame(uint32_t(osGetTime()));
    }
    progression.initializeKnightEquipment();
    if(progression_save_loaded && !player_.stageResume(save_data.player_health,save_data.player_effects)) {
        fatalScreen(&renderer,true,cfg,"Continue cancelled.","Invalid player vitals; saved progress preserved.");return false;
    }
    if (!prepared_) OscarController::initializeState(progression);
    prepared_ = true;
    const char* checkpoint=world_maps::name(world_maps::checkpointMap(save_data.checkpoint_entity));
    if(checkpoint)std::snprintf(checkpoint_map_,sizeof(checkpoint_map_),"%s",checkpoint);
    return true;
}
const char* PersistentSession::initialMap(const char* configured) const {
    return progression_save_loaded ? world_maps::name(progression.currentMap()) : configured;
}
}
