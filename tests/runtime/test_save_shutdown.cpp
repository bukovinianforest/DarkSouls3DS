#include "runtime/save_shutdown.h"
#include "gameplay/progression/save_worker_3ds.h"
#include "gameplay/progression/character_creation.h"
#include <atomic>
#include <chrono>
#include <thread>
#include <cstdio>
#include <string>
#include <cerrno>
#include <unistd.h>
#include <sys/wait.h>
#include <csignal>
#include <exception>
using namespace ds::gameplay;
std::atomic<bool> held{false},entered{false};std::atomic<unsigned> fault{0},writes{0};
extern "C" ssize_t __real_write(int,const void*,size_t);
extern "C" ssize_t __wrap_write(int fd,const void* p,size_t n){++writes;entered=true;while(held)std::this_thread::sleep_for(std::chrono::milliseconds(1));if(fault.load()>0 && fault.fetch_sub(1)>0){errno=ENOSPC;return -1;}return __real_write(fd,p,n);}
unsigned checks=0,failures=0;
#define CHECK(x) do{++checks;if(!(x)){++failures;printf("FAIL %d %s\n",__LINE__,#x);}}while(0)
int slowFinal(){char root[]="/tmp/ds-final-save-XXXXXX";int fd=mkstemp(root);close(fd);unlink(root);ProgressionState p;p.newGame();AsylumSaveData data;data.progression=p.snapshot();ProgressionSaveWorker worker;CHECK(worker.start(root));held=true;CHECK(worker.submit(data,1));while(!entered)std::this_thread::yield();p.addSouls(12);data.progression=p.snapshot();CHECK(worker.submit(data,2));p.addSouls(39);data.progression=p.snapshot();CHECK(!worker.submit(data,3));std::thread release([]{std::this_thread::sleep_for(std::chrono::milliseconds(5100));held=false;});unsigned pumps=0;
#ifdef BASELINE
 auto result=ds::runtime::finishSave(true,worker,[&]{return AsylumSaveCodec::saveFile(root,data);});
#else
 auto result=ds::runtime::finishSave(true,worker,data,3,[&]{++pumps;return true;});
#endif
 release.join();CHECK(result.joined);CHECK(result.stored);CHECK(worker.stop());AsylumSaveData loaded;CHECK(AsylumSaveCodec::loadPrimaryFile(root,&loaded));CHECK(loaded.progression.souls==51);
#ifndef BASELINE
 CHECK(pumps>0);CHECK(!worker.submit(data,4));CHECK(worker.finalStored());
#endif
 for(const auto* suffix:{"",".bak",".tmp"}){std::string path=std::string(root)+suffix;unlink(path.c_str());}printf("save final regression: checks=%u failures=%u pumps=%u writes=%u\n",checks,failures,pumps,writes.load());return failures?1:0;}

static void edges() {
    char root[]="/tmp/ds-final-edge-XXXXXX";const int fd=mkstemp(root);close(fd);unlink(root);
    ProgressionState state;state.newGame();state.addSouls(42);
    AsylumSaveData before;before.progression=state.snapshot();CHECK(AsylumSaveCodec::saveFile(root,before));
    state.addSouls(9);AsylumSaveData final;final.progression=state.snapshot();
    // Distinct checkpoint data with the SAME revision must still reach storage.
    final.checkpoint_valid=true;final.checkpoint_entity=1812961;final.checkpoint_position={33.34f,193.65f,26.47f};
    for(unsigned failed_writes:{1u,2u}) {
        CHECK(AsylumSaveCodec::saveFile(root,before));ProgressionSaveWorker w;CHECK(w.start(root));
        fault=failed_writes;const auto start=writes.load();
        const auto result=ds::runtime::finishSave(true,w,final,7,[]{return true;});
        CHECK(result.joined);CHECK(result.stored==(failed_writes==1));CHECK(w.failures()==failed_writes);
        CHECK(writes.load()-start==2);CHECK(!w.seal(before,8));CHECK(!w.submit(before,8));
        AsylumSaveData loaded;CHECK(AsylumSaveCodec::loadPrimaryFile(root,&loaded));
        uint8_t expected[AsylumSaveCodec::kMaxEncodedBytes],actual[AsylumSaveCodec::kMaxEncodedBytes];
        const auto n=AsylumSaveCodec::encode(failed_writes==1?final:before,expected,sizeof(expected));
        CHECK(AsylumSaveCodec::encode(loaded,actual,sizeof(actual))==n);CHECK(!memcmp(actual,expected,n));
        CHECK(w.stop());
    }
    for(bool cancel:{false,true}) {
        ProgressionSaveWorker w;CHECK(w.start(root));held=true;entered=false;
        CHECK(w.submit(before,1));while(!entered)std::this_thread::yield();unsigned pumps=0;
        const auto result=ds::runtime::finishSave(true,w,final,2,[&]{++pumps;return !cancel;},2);
        CHECK(!result.joined && !result.stored);CHECK(pumps==(cancel?1u:2u));
        CHECK(!w.seal(before,3));CHECK(!w.submit(before,3));
        // Deadline does not free the live worker or its snapshot. Complete it,
        // join, and inspect the same committed snapshot before owner destruction.
        const auto original=final;final=before;held=false;CHECK(w.stop(1000000000ULL));final=original;CHECK(w.finalStored());CHECK(w.writtenRevision()==2);
        AsylumSaveData loaded;CHECK(AsylumSaveCodec::loadPrimaryFile(root,&loaded));CHECK(loaded.progression.souls==51);
    }
    ProgressionSaveWorker disabled;const auto result=ds::runtime::finishSave(false,disabled,final,2,[]{return true;});
    CHECK(result.joined && result.stored);
    for(const auto* suffix:{"",".bak",".tmp"}){std::string path=std::string(root)+suffix;unlink(path.c_str());}
}
// The SDK stand-in throws on svcExitProcess. A noexcept destructor therefore
// reaches terminate in this child; production svcExitProcess never returns.
static void stuckOwner() {
    char root[]="/tmp/ds-stuck-owner-XXXXXX";const int fd=mkstemp(root);close(fd);unlink(root);
    const auto pid=fork();CHECK(pid>=0);if(pid<0)return;
    if(!pid) {
        std::set_terminate([]{_exit(fake3ds::process_exit_order.load()>0 && held.load()?0:5);});
        entered=false;held=true;
        { ProgressionSaveWorker w;AsylumSaveData data;ProgressionState p;p.newGame();data.progression=p.snapshot();
          if(!w.start(root) || !w.submit(data,1))_exit(4);
          while(!entered)std::this_thread::yield();
        }
        _exit(3); // Baseline retains State but returns toward global heap teardown.
    }
    int status=0;pid_t result=0;const auto end=std::chrono::steady_clock::now()+std::chrono::seconds(8);
    while((result=waitpid(pid,&status,WNOHANG))==0 && std::chrono::steady_clock::now()<end)
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    CHECK(result==pid);if(!result){kill(pid,SIGKILL);waitpid(pid,&status,0);}
    CHECK(WIFEXITED(status) && WEXITSTATUS(status)==0);
    for(const auto* suffix:{"",".bak",".tmp"}){std::string path=std::string(root)+suffix;unlink(path.c_str());}
}
static void sameSnapshot(const AsylumSaveData& expected,const AsylumSaveData& actual) {
    uint8_t a[AsylumSaveCodec::kMaxEncodedBytes],b[AsylumSaveCodec::kMaxEncodedBytes];
    const auto n=AsylumSaveCodec::encode(expected,a,sizeof(a));
    CHECK(n && a[4]==AsylumSaveCodec::kVersion && expected.progression.version==ProgressionState::Snapshot{}.version);
    CHECK(AsylumSaveCodec::encode(actual,b,sizeof(b))==n);
    CHECK(!memcmp(a,b,n)); // Every serialized field, excluding C++ padding.
}
static void integratedWarrior() {
    CharacterDraft draft;draft.source_class=3000;draft.hair=1;draft.gift_row=2407;
    std::strcpy(draft.name,"Final Warrior");ProgressionState p;
    CHECK(buildCreatedCharacter(draft,91,&p));
    CHECK(p.add(201,5) && p.add(292,3) && p.add(500,3) && p.add(401,2));
    CHECK(p.consumeResourceItem(500).consumed);p.addSouls(1234);
    CHECK(p.loseSouls({1,2,3})); // A previous bloodstain, separate from carried resources.
    p.addSouls(5678);CHECK(p.consumeResourceItem(500).consumed);
    CHECK(p.add(inventoryKey(ItemKind::Accessory,126),2));
    CHECK(p.equip(EquipmentSlot::Ring2,126));
    CHECK(p.setFlag(11810002) && p.setFlag(11810000));
    const uint32_t items[]={201,292,500,401,0};
    for(unsigned i=0;i<5;++i)CHECK(p.assignQuickSlot(i,items[i]));
    CHECK(p.selectQuickSlot(2));
    AsylumSaveData final;final.progression=p.snapshot();final.checkpoint_valid=true;
    final.player_health=43.25f;
    final.player_effects={82,82,.25f,127.5f,.125f,5251,false};
    final.checkpoint_entity=1812961;final.checkpoint_position={33.34f,193.65f,26.47f};final.checkpoint_yaw=0.75f;
    const auto expected=final;char root[]="/tmp/ds-warrior-final-XXXXXX";
    const int fd=mkstemp(root);CHECK(fd>=0);close(fd);unlink(root);
    {
        ProgressionSaveWorker w;CHECK(w.start(root));held=true;entered=false;
        AsylumSaveData old;ProgressionState knight;knight.newGame();old.progression=knight.snapshot();
        CHECK(w.submit(old,1));while(!entered)std::this_thread::yield();
        CHECK(w.submit(old,2));CHECK(!w.submit(old,3));
        CHECK(w.seal(final,p.revision()));final={}; // Producer storage no longer holds Warrior.
        CHECK(!w.finalStored() && !w.submit(old,4));held=false;
        CHECK(w.stop(2000000000ULL));CHECK(w.finalStored());
        AsylumSaveData loaded;CHECK(AsylumSaveCodec::loadPrimaryFile(root,&loaded));
        sameSnapshot(expected,loaded);ProgressionState restored;CHECK(restored.restore(loaded.progression));
        CHECK(loaded.player_health==43.25f && loaded.player_effects.ailments[0].remaining==127.5f && loaded.player_effects.ailments[0].tick_wait==.125f);
        CHECK(restored.sourceClass()==3000 && restored.hair()==1 && !strcmp(restored.characterName(),draft.name));
        CHECK(restored.stats()==p.stats() && restored.weapon()==201000 && restored.shield()==1450000);
        CHECK(restored.equipped(EquipmentSlot::Head)==210000 && restored.equipped(EquipmentSlot::Legs)==213000);
        CHECK(restored.equipped(EquipmentSlot::Ring1)==111 && restored.equipped(EquipmentSlot::Ring2)==126);
        CHECK(restored.quantity(ItemKind::Accessory,126)==2 && restored.activeQuickSlot()==2);
        CHECK(restored.souls()==5678 && restored.humanity()==1 && restored.recovery().souls==1234 && restored.recovery().humanity==1);
        CHECK(restored.flag(11810002) && restored.flag(11810000));
        auto normalized=loaded;normalized.progression=restored.snapshot();sameSnapshot(expected,normalized);
    } // Joined worker/State cleanup is sanitizer-observed.
    for(const auto* suffix:{"",".bak",".tmp"}){std::string path=std::string(root)+suffix;unlink(path.c_str());}
}
static void existingSave(const char* path,unsigned expected_class,unsigned expected_envelope) {
    FILE* f=fopen(path,"rb");CHECK(f);if(!f)return;uint8_t header[6]{};
    CHECK(fread(header,1,sizeof(header),f)==sizeof(header));fclose(f);CHECK(header[4]==expected_envelope);
    AsylumSaveData data;CHECK(AsylumSaveCodec::loadPrimaryFile(path,&data));
    ProgressionState p;CHECK(p.restore(data.progression));CHECK(p.sourceClass()==expected_class);
    if(expected_envelope<12){CHECK(p.activeQuickSlot()==0);CHECK(p.quickItem(0)==data.progression.consumable);}
    uint8_t bytes[AsylumSaveCodec::kMaxEncodedBytes];const auto n=AsylumSaveCodec::encode(data,bytes,sizeof(bytes));
    CHECK(n && bytes[4]==AsylumSaveCodec::kVersion);AsylumSaveData reloaded;CHECK(AsylumSaveCodec::decode(bytes,n,&reloaded));
    ProgressionState q;CHECK(q.restore(reloaded.progression));
    auto normalized=reloaded;normalized.progression=q.snapshot();sameSnapshot(data,normalized);
    printf("existing save restored: class=%u envelope=%u->13 name=%s hair=%u active=%u\n",expected_class,expected_envelope,q.characterName(),unsigned(q.hair()),q.activeQuickSlot());
}
int main(int argc,char** argv){slowFinal();edges();stuckOwner();integratedWarrior();
    if(argc==3){existingSave(argv[1],3001,11);existingSave(argv[2],3000,12);}
    else if(argc!=1)CHECK(false);
    printf("save shutdown focused: checks=%u failures=%u snapshot_bytes=%zu\n",checks,failures,sizeof(AsylumSaveData));return failures?1:0;}
