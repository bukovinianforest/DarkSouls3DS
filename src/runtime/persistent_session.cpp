#include "persistent_session.h"
#include "map_paths.h"
#include "player_files.h"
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
    absent_maps_=absentMaps(cfg.data_root);
    if(absent_maps_)logf("maps not in the data: %08lx",(unsigned long)absent_maps_);
    {
    // A map without a module has no checkpoint of its own: such a session never touches a save.
    progression_save_enabled= world_maps::hasModule(world_maps::id(cfg.map)) && !cfg.dev_start_cell && !cfg.dev_boss_arena &&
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
                char player_dir[192],file[48],dir[224],path[256];
                std::snprintf(player_dir,sizeof(player_dir),"%s/maps/%s/chars/c0000",cfg.data_root,map);
                std::snprintf(file,sizeof(file),"%s.dsa",appearance);
                if(!playerFileDir(player_dir,file,dir,sizeof(dir)))return false;
                std::snprintf(path,sizeof(path),"%s/%s",dir,file);
                CharacterData data;const auto result=loadCharacter(path,&data);
                bool outfit_ready=true;
                const uint64_t mask=equipmentDisplayMask(candidate);uint64_t available=0;
                for(unsigned i=0;i<data.material_count;++i)if(data.materials[i].reserved && data.materials[i].reserved<=64)available|=1ull<<(data.materials[i].reserved-1);
                outfit_ready=(available&(mask&~(1ull<<31)))==(mask&~(1ull<<31));
                // Pack armor (a caster class's outfit) is not in c0000: its ar_<id>.dsa must be on the card.
                for(unsigned slot=4;slot<8;++slot) {
                    const uint32_t armor=player_body_source::packArmor(candidate.equipped(EquipmentSlot(slot)));
                    if(!armor)continue;
                    std::snprintf(file,sizeof(file),"ar_%lu.dsa",(unsigned long)armor);
                    outfit_ready&=playerFileExists(player_dir,file);
                }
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
            const char* why=saveRefusalText(save_migration);
            fatalScreen(&renderer,true,cfg,"Continue cancelled.",why?why:"Save changed or failed validation; no new game was started.");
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
    const char* checkpoint=mapName(world_maps::checkpointMap(save_data.checkpoint_entity));
    if(checkpoint)std::snprintf(checkpoint_map_,sizeof(checkpoint_map_),"%s",checkpoint);
    return true;
}
const char* PersistentSession::initialMap(const char* configured) const {
    return progression_save_loaded ? mapName(world_maps::place(progression.currentMap())) : configured;
}
}
