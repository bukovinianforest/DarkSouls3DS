// Host boundary implementations for services which are outside this input-only test.
#include "runtime/game_runtime.h"
#include <cstdlib>
#include <cstdio>
namespace { [[noreturn]] void unexpected(const char* name){std::fprintf(stderr,"unexpected host service: %s\n",name);std::abort();} }
namespace ds::app {
// The fixture supplies normalized HID edges. Physical Old/New/CPP transport is
// covered separately by input_devices tests and never acquired by this target.
DeviceInput InputDevices::scan(){return {hidKeysHeld(),hidKeysDown(),hidKeysUp(),{},false};}
void GameApp::shutdown() {}
void* allocateRemoBytes(size_t bytes){return std::malloc(bytes);}
void releaseRemoBytes(void* p){std::free(p);}
void logf(const char* fmt,...){va_list ap;va_start(ap,fmt);std::vprintf(fmt,ap);std::putchar('\n');va_end(ap);}
void AppLog::stop(uint32_t,uint32_t){if(started_)unexpected("AppLog initialized in input test");}
}
namespace ds {
void* Renderer::allocGeometry(uint32_t){unexpected("GPU allocation");}
void Renderer::freeGeometry(void*){unexpected("GPU free");}
void Renderer::geometryWritten(void*,uint32_t){unexpected("GPU upload");}
void Renderer::geometryEvent(ResourceOp,uint32_t,int,void*,uint32_t){unexpected("GPU event");}
bool TextureCache::acquire(uint32_t){unexpected("texture acquire");}
void TextureCache::release(uint32_t){unexpected("texture release");}
bool TextureCache::importPending(uint32_t)const{return false;} // nothing is acquired here
bool TextureCache::ready(uint32_t)const{unexpected("texture ready");}
bool TextureCache::hold(uint32_t){unexpected("texture hold");}
bool TextureCache::beginBackgroundRead(uint32_t,TextureRead*){unexpected("texture read");}
void TextureCache::finishBackgroundRead(uint32_t,bool,uint32_t){unexpected("texture read");}
void Ndsp3dsBackend::shutdown(){if(ready_)unexpected("DSP acquired");}
bool Ndsp3dsBackend::resident(uint32_t)const{unexpected("DSP resident");}
void Ndsp3dsBackend::want(uint32_t){unexpected("DSP want");}
void Ndsp3dsBackend::update(){unexpected("DSP update");}
// The streamed bank is not opened by these suites: only its destructor runs.
void SlotReader::stop(){}
bool Ndsp3dsSampleReader::request(uint32_t,uint32_t,uint32_t,uint8_t*){unexpected("sample read");}
SampleReader::State Ndsp3dsSampleReader::state(uint32_t){unexpected("sample read state");}
bool Ndsp3dsBackend::upload(const SoundBankData&){unexpected("DSP upload");}
void Ndsp3dsBackend::release(){unexpected("DSP release");}
bool Ndsp3dsBackend::start(uint32_t,uint32_t,float,float){unexpected("DSP start");}
bool Ndsp3dsBackend::startLoop(uint32_t,uint32_t,float,float){unexpected("DSP loop start");}
void Ndsp3dsBackend::setGains(uint32_t,float,float){unexpected("DSP gains");}
void Ndsp3dsBackend::stop(uint32_t){unexpected("DSP stop");}
bool Ndsp3dsBackend::playing(uint32_t)const{unexpected("DSP playing");}
bool Ndsp3dsBackend::overlayReserve(uint32_t){unexpected("DSP overlay reserve");}
bool Ndsp3dsBackend::overlayCommit(const SoundBankData&){unexpected("DSP overlay commit");}
bool Ndsp3dsBackend::overlayRelease(){unexpected("DSP overlay release");}
void Ndsp3dsStreamer::shutdown(){if(ready_)unexpected("streamer acquired");}
bool Ndsp3dsStreamer::start(uint32_t,uint32_t,uint32_t){unexpected("stream start");}
bool Ndsp3dsStreamer::startIntroLoop(uint32_t,uint32_t,uint32_t){unexpected("stream intro");}
bool Ndsp3dsStreamer::startOneShot(uint32_t,uint32_t){unexpected("stream oneshot");}
void Ndsp3dsStreamer::stop(uint32_t){unexpected("stream stop");}
void Ndsp3dsStreamer::setGains(uint32_t,const float[4]){unexpected("stream gains");}
void Ndsp3dsStreamer::pump(){unexpected("stream pump");}
void ThreadedBlobReader::stop(){if(thread_)unexpected("reader acquired");}
bool ThreadedBlobReader::submit(const SceneData*,uint32_t,int,uint8_t*,bool){unexpected("reader submit");}
bool ThreadedBlobReader::resume(const SceneData*,uint32_t,int,uint8_t*,bool,uint32_t){unexpected("reader resume");}
bool ThreadedBlobReader::submitFile(const TextureRead&){unexpected("reader file");}
int ThreadedBlobReader::poll(){unexpected("reader poll");}
void ThreadedBlobReader::wait(){unexpected("reader wait");}
bool ThreadedBlobReader::enqueue(const SceneData*,uint32_t,int,uint8_t*,bool){unexpected("reader enqueue");}
int ThreadedBlobReader::pollQueued(uint32_t){unexpected("reader queue poll");}
}
namespace ds::gameplay {
OriginalAi::~OriginalAi(){if(impl_)unexpected("AI VM acquired in input-only fixture");}
const OriginalAiData* OriginalAi::data()const{unexpected("AI input observation");}
size_t OriginalAi::memoryBytes()const{unexpected("AI memory observation in isolated input fixture");}
bool OriginalAiData::contains(uint32_t,Vec3,bool&)const{unexpected("AI region observation");}
}
namespace ds::runtime {
int animationIndex(const CharacterData& c,uint32_t id) {
    for(uint32_t i=0;i<c.anim_count;++i)if(c.anims[i].id==id)return int(i);
    return -1;
}
void MapSession::shutdown(){if(coll.data || coll_bvh.data || world.valid())unexpected("host collision fixture not released");}
void MapSession::releaseRemoObjects(){unexpected("REMO objects");}
void GameRuntime::shutdown(bool){if(initialized_ || activated_)unexpected("full runtime initialized in input-only fixture");}
void GameRuntime::updateLockAndInteractions(Frame& f){updateCrowNest(f);} // Actual source nest lifecycle, no actor/door fixture.
void GameRuntime::releaseLock(LockLoss reason){lock.release(reason);follow.clearLockTarget();}
bool GameRuntime::beginConsumable(uint32_t,bool){unexpected("consumable input");}
bool GameRuntime::beginSpellCast(uint8_t,bool){unexpected("spell cast input");}
void GameRuntime::drawLauncher(bool,float){unexpected("bow or crossbow input");}
void GameRuntime::applyPlayerBuffSettings(){unexpected("player effect change");}
bool GameRuntime::commitHomeward(uint32_t,uint32_t){unexpected("Homeward commit");}
bool GameRuntime::commitWarp(uint32_t){unexpected("warp commit");}
void requestPlayerSparePack(Actors*,bool wanted,bool stone,bool lens){if(wanted || stone || lens)unexpected("spare clip pack");}
bool actionClip(const CharacterData&,uint32_t,CharacterController::ActionClip*){unexpected("action clip");}
bool GameRuntime::changePlayerEquipment(const ds::ui::UIAction&){unexpected("equipment transaction outside input-only fixture");}
void GameRuntime::configurePlayerItems(){unexpected("equipment change");}
// The first frame applies the saved curse (true); a level up is outside this suite.
void GameRuntime::refreshPlayerStats(bool curse){if(!curse)unexpected("stats change");}
void GameRuntime::equipmentImproved(){unexpected("equipment improvement");}
bool GameRuntime::nearBonfire(uint32_t)const{unexpected("bonfire interaction");}
void GameRuntime::respawn(const char*){unexpected("respawn");}
void GameRuntime::saveProgression(bool){unexpected("save mutation");}
Vec3 actorFeet(const Actors*,int){unexpected("actor body");}
uint32_t sourceBossBodies(const SourceBoss&,const Vec3&,gameplay::Body*,uint32_t){unexpected("boss body");}
int asylumDoorIndex(const Actors&,uint32_t){unexpected("Asylum door");}
uint32_t asylumDoorEntity(const char*){unexpected("Asylum entity");}
int bindPlayerEvades(Actors*,CharacterController&,const SourceActionInputs&,unsigned){unexpected("evade binding");}
void bindPlayerReactionWindows(Actors*,CharacterController&,const SourceActionInputs&,uint32_t,uint32_t){unexpected("guard binding");}
void placeAtEntity(FreeCamera*,const dsf::Entity&){unexpected("entity placement");}
bool playerEquipmentPresent(const CharacterData&,uint32_t,bool){unexpected("equipment presence");}
bool playerEquipmentPresent(const Actors*,uint32_t,bool){unexpected("equipment presence");}
void printOverlayStatic(bool,bool){}
bool publishOscarDialogue(ds::ui::DualScreenUI&,const OscarController&,const OscarDialogueBank&){unexpected("Oscar dialogue");}
bool startPlayerAttack(Actors*,CharacterController*,uint32_t,bool,float,uint32_t,const CharacterStats&,uint32_t){unexpected("attack");}
bool startPlayerLeftAttack(Actors*,CharacterController*,uint32_t,uint32_t,float,const CharacterStats&){unexpected("left attack");}
uint8_t weaponPackGroup(uint32_t){unexpected("weapon pack class");}
int GameRuntime::playerFloor(){return -1;} // a plain floor: no map floor effects here
void GameRuntime::burnOnFloor(int material,float){if(material>=0)unexpected("a burning floor");}
bool GameRuntime::bindPlayerLocomotion(){unexpected("deep-water movement clips");}
void GameRuntime::streamWeaponPacks(){if(map_.actors.weapon_packs_active)unexpected("weapon pack stream");}
int findEnemyAi(const Actors*,int){unexpected("NPC query outside input-only fixture");}
bool GameRuntime::startPlayerHandSwitch(){unexpected("stance switch outside input-only fixture");}
void GameRuntime::applyPlayerHandMode(){unexpected("hand mode outside input-only fixture");}
void GameRuntime::swapPlayerHand(bool){unexpected("weapon swap outside input-only fixture");}
void GameRuntime::cyclePlayerSpell(){unexpected("spell swap outside input-only fixture");}
void GameRuntime::bindFallClips(){}                       // no player model here: the pose of the ground stays
void GameRuntime::landPlayer(float){}
void GameRuntime::advancePlayerHands(float,uint32_t,float,bool){
    // The real polling loop visits this lifecycle even without an equipped
    // animation owner. Exercise that inactive boundary; fail if a test attempts
    // to use this input-only fixture as a hand-animation implementation.
    if(persistent_.player_.hands().running())unexpected("active hand lifecycle outside input-only fixture");
}
bool startPlayerBackstab(Actors*,CharacterController&,uint32_t,uint32_t,const CharacterStats&,const CollisionQuery&,const WorldCollision&){return false;}
bool startPlayerRiposte(Actors*,CharacterController&,uint32_t,uint32_t,const CharacterStats&,const CollisionQuery&,const WorldCollision&){unexpected("riposte outside input-only fixture");}
bool startPlayerParry(Actors*,CharacterController&,uint32_t,uint32_t,const CharacterStats&){unexpected("parry outside input-only fixture");}
bool startPlayerBackstep(Actors*,CharacterController&,uint32_t,uint32_t,const CharacterStats&){unexpected("backstep outside input-only fixture");}
int nearestTarget(const Actors*,const Vec3&,float*){unexpected("NPC query outside input-only fixture");}
void advanceEnemyAilments(Actors*,ProgressionState&,const WorldCollision&,float){} // no actors in this fixture
void advanceEnemyFalls(Actors*,ProgressionState&,const WorldCollision&,const CollisionQuery&,const MapFallTriggers&,float){} // nor here
void advanceRevivals(Actors*,ProgressionState&,const WorldCollision&,float){} // actor_revival.cpp: no necromancer here

}
