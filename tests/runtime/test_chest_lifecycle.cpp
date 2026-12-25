#include "gameplay/progression/chest_lifecycle.h"
#include "gameplay/progression/asylum_events.h"
#include "gameplay/core/fixed_step.h"
#include <cassert>
#include <cstdio>
#include <limits>
#include <vector>
using namespace ds::gameplay;

int main() {
    using R=ProgressionState::LotResult;
    for(const auto& source:world_source::kChests) {
        const world_source::Object* object=nullptr;
        for(const auto& o:world_source::kObjects)if(o.map==source.map && o.entity==source.entity)object=&o;
        assert(object);
        for(unsigned schedule=0;schedule<6;++schedule) {
            ProgressionState p;p.newGame(7);assert(p.enterMap(source.map));
            const auto revision=p.revision();
            assert(ChestLifecycle::collect(source,p)==R::UnknownLot && p.revision()==revision);
            assert(ChestLifecycle::eligible(*object,p)==WorldObjectPolicy::Result::Ready);
            ChestLifecycle event;assert(event.begin(&source,3) && !event.begin(&source,3));
            FixedStep clock;float elapsed=0;bool enabled=false;
            for(unsigned f=0;f<100 && !enabled;++f) {
                const double dt=schedule==0?1./60:schedule==1?1./30:schedule==2?1./20:
                    f%13==12?(schedule==4?.1:schedule==5?.2:1./20):f%2?1./60:1./30;
                const int steps=clock.advance(dt);
                for(int k=0;k<steps && !enabled;++k) {
                    elapsed+=FixedStep::kStep;
                    const auto result=event.tick(FixedStep::kStep,true,p);
                    assert(result!=ChestLifecycle::Tick::Failed);
                    enabled=result==ChestLifecycle::Tick::Enabled;
                    assert(enabled==(elapsed+1e-6f>=source.delay));
                }
            }
            assert(enabled && !event.active() && p.flag(source.opened_flag));
            // Enabling a treasure is not an item transaction.
            for(const auto& row:world_source::kChestLotRows)if(row.lot==source.lot)assert(!p.flag(row.flag));
            const auto before=p.snapshot();
            assert(ChestLifecycle::collect(source,p)==R::Awarded);
            const auto collected=p.revision();
            assert(ChestLifecycle::collect(source,p)==R::AlreadyAwarded && p.revision()==collected);
            assert(p.snapshot().loot_rng==before.loot_rng);
            AsylumSaveData save;save.progression=p.snapshot();std::vector<uint8_t> bytes(AsylumSaveCodec::kMaxEncodedBytes);
            const auto size=AsylumSaveCodec::encode(save,bytes.data(),bytes.size());assert(size>0 && bytes[4]==AsylumSaveCodec::kVersion);
            AsylumSaveData decoded;assert(AsylumSaveCodec::decode(bytes.data(),size,&decoded));
            ProgressionState reload;assert(reload.restore(decoded.progression));
            assert(ChestLifecycle::eligible(*object,reload)==WorldObjectPolicy::Result::AlreadyOpen);
            assert(ChestLifecycle::collect(source,reload)==R::AlreadyAwarded);
            assert(reload.snapshot().version==ProgressionState::Snapshot{}.version);
        }
    }
    const auto& c=world_source::kChests[0];ProgressionState p;p.newGame();assert(p.enterMap(c.map));
    ChestLifecycle invalid;assert(invalid.begin(&c,0));
    assert(invalid.tick(.01f,false,p)==ChestLifecycle::Tick::Failed && !invalid.active() && !p.flag(c.opened_flag));
    assert(invalid.begin(&c,0));invalid.clear();assert(invalid.tick(1,true,p)==ChestLifecycle::Tick::None && !p.flag(c.opened_flag));
    assert(invalid.begin(&c,0));assert(invalid.tick(std::numeric_limits<float>::quiet_NaN(),true,p)==ChestLifecycle::Tick::Failed);
    assert(!ChestLifecycle::source(1002,1021690)); // separate recovery chest
    // Capacity failure must not partially award the two-row Morning Star/Talisman lot.
    const auto& chain=world_source::kChests[1];ProgressionState full;full.newGame();assert(full.enterMap(chain.map));
    assert(full.setFlag(chain.opened_flag));
    for(uint32_t i=0;i<ProgressionState::kMaxGoods-1;++i)assert(full.add(900000+i,1));
    const auto count=full.snapshot().goods_count;
    const auto revision=full.revision();
    assert(ChestLifecycle::collect(chain,full)==R::Capacity);
    assert(full.snapshot().goods_count==count && full.revision()==revision);
    assert(!full.quantity(ItemKind::Weapon,802000) && !full.quantity(ItemKind::Weapon,1360000) && !full.flag(51020180));
    ProgressionState flags;flags.newGame();assert(flags.enterMap(c.map));
    while(flags.setFlag(900000000u+flags.snapshot().flags_count)){}
    const world_source::Object* o=WorldObjectPolicy::object(c.map,"o0110_0000");assert(o);
    assert(ChestLifecycle::eligible(*o,flags)==WorldObjectPolicy::Result::Capacity);
    std::puts("Source chest lifecycle: six bindings, source delay at60/30/20 and stalls, separate loot, exactly-once shared-flag chain, codec10/12, capacity rollback, invalid owner/unload PASS");
}
