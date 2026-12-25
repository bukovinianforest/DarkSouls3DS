#include "gameplay/progression/female_merchant.h"
#include "gameplay/progression/male_merchant_source_tables.h"
#include "gameplay/progression/oscar_dialogue.h"
#include "gameplay/progression/merchant_text.h"
#include "gameplay/progression/talk_geometry.h"
#include <limits>
#include <array>
#include <cstdio>
#include <cstring>
#include <set>
#include <string>
using namespace ds::gameplay;
static unsigned checks=0,failures=0;
#define CHECK(x) do{++checks;if(!(x)){++failures;std::fprintf(stderr,"FAIL %d: %s\n",__LINE__,#x);}}while(0)
using Encoded=std::array<uint8_t,AsylumSaveCodec::kMaxEncodedBytes>;
static Encoded save(const ProgressionState& p) {
    AsylumSaveData data{};data.progression=p.snapshot();Encoded bytes{};
    CHECK(AsylumSaveCodec::encode(data,bytes.data(),bytes.size())>0);return bytes;
}
static ProgressionState fresh(uint32_t map) {
    ProgressionState p;p.newGame(7);CHECK(p.enterMap(map));p.addSouls(1000000);return p;
}
static void finish(Merchant& m,ProgressionState& p,unsigned lines) {
    for(unsigned i=0;i<lines;++i)CHECK(m.advance(p,lines));
}
static void profiles() {
    std::set<uint32_t> ledger;
    for(const auto* profile:{&female_merchant_profile::kProfile,&male_merchant_source::kProfile}) {
        for(unsigned i=0;i<profile->item_count;++i) {
            const auto& row=profile->items[i];CHECK(MerchantTransaction::valid(row));
            for(unsigned j=0;j<MerchantTransaction::kLedgerSlots;++j)
                CHECK(ledger.insert(MerchantTransaction::stockLedger(row.row,j)).second);
            auto p=fresh(profile->map);Merchant m(*profile);
            const auto key=inventoryKey(ItemKind(row.category),row.item),before=p.quantity(key),souls=p.souls();
            CHECK(m.buy(i,p)==Merchant::Purchase::Bought);
            CHECK(p.quantity(key)==before+1);CHECK(p.souls()==souls-row.price);
            CHECK(m.remaining(i,p)==(row.quantity<0?UINT32_MAX:unsigned(row.quantity-1)));
            if(row.quantity==1)CHECK(p.flag(row.flag));
        }
        auto p=fresh(profile->map);Merchant m(*profile);
        CHECK(m.open(p));CHECK(!m.open(p));CHECK(!m.bind(*profile));
        CHECK(m.state()==(profile->entity==6230?29:27));
        CHECK(!m.advance(p,0));finish(m,p,profile->entity==6230?5:1);
        CHECK(m.stage()==Merchant::Stage::Menu);CHECK(m.choose(0,p));
        m.page(-1);CHECK(m.page()==(m.itemCount()+2)/3-1);m.page(1);CHECK(m.page()==0);
        CHECK(!m.choose(3,p));CHECK(m.choose(0,p));
        const auto before=save(p);m.back();CHECK(save(p)==before);
        CHECK(m.confirm(p)==Merchant::Purchase::Invalid);CHECK(save(p)==before);
        CHECK(m.choose(0,p));CHECK(m.confirm(p)==Merchant::Purchase::Bought);
        const auto after=save(p);CHECK(m.confirm(p)==Merchant::Purchase::Invalid);CHECK(save(p)==after);
        CHECK(m.choose(1,p));CHECK(p.setFlag(profile->hostile_flag));
        const auto hostile=save(p);CHECK(m.confirm(p)==Merchant::Purchase::Invalid);CHECK(save(p)==hostile);
        m.close();CHECK(!m.open(p));CHECK(p.setFlag(profile->hostile_flag,false));
        CHECK(p.setFlag(profile->dead_flag));CHECK(!m.open(p));
        CHECK(m.buy(1,p)==Merchant::Purchase::Invalid);
        CHECK(p.setFlag(profile->dead_flag,false));CHECK(p.enterMap(1801));CHECK(!m.open(p));
    }
}
static void stockAndFailure() {
    auto p=fresh(1002);Merchant f(female_merchant_profile::kProfile);
    CHECK(f.buy(7,p,3)==Merchant::Purchase::Bought);CHECK(f.remaining(7,p)==1);
    CHECK(!p.flag(11017190));const auto before=save(p);
    CHECK(f.buy(7,p,2)==Merchant::Purchase::SoldOut);CHECK(save(p)==before);
    CHECK(f.buy(7,p)==Merchant::Purchase::Bought);CHECK(p.flag(11017190));
    CHECK(f.remaining(7,p)==0);
    AsylumSaveData decoded{},encoded{};encoded.progression=p.snapshot();Encoded bytes{};
    const auto size=AsylumSaveCodec::encode(encoded,bytes.data(),bytes.size());CHECK(size>0);
    CHECK(AsylumSaveCodec::decode(bytes.data(),size,&decoded));
    ProgressionState restored;CHECK(restored.restore(decoded.progression));CHECK(f.remaining(7,restored)==0);
    CHECK(restored.enterMap(1001));Merchant m(male_merchant_source::kProfile);
    CHECK(m.remaining(0,restored)==1);CHECK(m.buy(0,restored)==Merchant::Purchase::Bought);
    CHECK(restored.enterMap(1002));CHECK(f.remaining(7,restored)==0);
    // Non-prefix ledger restoration still consumes a new slot exactly once.
    auto holes=fresh(1002);CHECK(holes.setFlag(FemaleMerchant::stockLedger(1207,1)));
    CHECK(f.remaining(7,holes)==3);CHECK(f.buy(7,holes)==Merchant::Purchase::Bought);
    CHECK(f.remaining(7,holes)==2);CHECK(holes.flag(FemaleMerchant::stockLedger(1207,0)));
    // A record of the stock that finds no room rolls the entire transaction back (the row's own flag has a bit).
    auto full=fresh(1001);
    for(unsigned i=full.snapshot().flags_count;i<ProgressionState::kMaxFlags;++i)CHECK(full.setFlag(0x60000000u+i));
    const auto flag_full=save(full);CHECK(m.buy(0,full)==Merchant::Purchase::Capacity);CHECK(save(full)==flag_full);
    auto inventory=fresh(1001);auto snapshot=inventory.snapshot();
    while(snapshot.goods_count<ProgressionState::kMaxGoods) {
        const unsigned i=snapshot.goods_count++;snapshot.goods[i]=800000+i;snapshot.quantities[i]=1;
    }
    CHECK(inventory.restore(snapshot));const auto goods_full=save(inventory);
    CHECK(m.buy(1,inventory)==Merchant::Purchase::Capacity);CHECK(save(inventory)==goods_full);
    auto stack=fresh(1001);CHECK(stack.add(280,98));CHECK(m.buy(1,stack,2)==Merchant::Purchase::Capacity);
    CHECK(m.buy(1,stack)==Merchant::Purchase::Bought);CHECK(stack.quantity(280)==99);
    auto invalid=male_merchant_source::kShop[0];invalid.quantity=MerchantTransaction::kMaxStock+1;
    CHECK(MerchantTransaction::buy(invalid,stack,1,99)==Merchant::Purchase::Invalid);
    // Rows 4407 and 6420 of the shops hold 10 and 13: bought out one by one and in a lot, saved, and none left after.
    for(const int count:{10,13}) {
        auto big=male_merchant_source::kShop[1];big.row=count==10?4407:6420;big.quantity=int16_t(count);big.price=1;big.flag=0;
        auto buyer=fresh(1001);CHECK(MerchantTransaction::remaining(big,buyer)==unsigned(count));
        CHECK(MerchantTransaction::buy(big,buyer,9,99)==Merchant::Purchase::Bought && MerchantTransaction::remaining(big,buyer)==unsigned(count-9));
        AsylumSaveData kept{},read{};kept.progression=buyer.snapshot();Encoded wire{};
        const auto n=AsylumSaveCodec::encode(kept,wire.data(),wire.size());CHECK(n && AsylumSaveCodec::decode(wire.data(),n,&read));
        CHECK(buyer.restore(read.progression) && MerchantTransaction::remaining(big,buyer)==unsigned(count-9));
        for(int k=9;k<count;++k)CHECK(MerchantTransaction::buy(big,buyer,1,99)==Merchant::Purchase::Bought);
        CHECK(!MerchantTransaction::remaining(big,buyer) && MerchantTransaction::buy(big,buyer,1,99)==Merchant::Purchase::SoldOut);
    }
    invalid.quantity=-1;invalid.row=UINT32_MAX;CHECK(!MerchantTransaction::valid(invalid));
    invalid.row=1100;invalid.price=UINT32_MAX;
    const auto overflow=save(stack);CHECK(MerchantTransaction::buy(invalid,stack,99,99)==Merchant::Purchase::NoSouls);
    CHECK(save(stack)==overflow);CHECK(m.buy(34,stack)==Merchant::Purchase::Invalid);
    CHECK(m.buy(1,stack,0)==Merchant::Purchase::Invalid);
}
static void dialogue() {
    auto p=fresh(1001);Merchant m(male_merchant_source::kProfile);
    CHECK(m.open(p));finish(m,p,5);CHECK(p.flag(71010070)&&p.flag(11016100));
    CHECK(m.choose(1,p));CHECK(m.state()==16);finish(m,p,5);CHECK(p.flag(71010083));
    CHECK(m.choose(1,p));CHECK(m.state()==59);finish(m,p,2);
    CHECK(m.leave(p));CHECK(m.state()==1);finish(m,p,3);CHECK(!m.active());
    CHECK(m.open(p));CHECK(m.state()==15);finish(m,p,3);
    CHECK(m.leave(p));CHECK(m.state()==48);finish(m,p,4);
    CHECK(m.open(p));finish(m,p,3);CHECK(m.leave(p));CHECK(m.state()==49);finish(m,p,3);
    CHECK(!p.flag(71010073)&&!p.flag(71010074));
    CHECK(m.open(p));finish(m,p,3);CHECK(m.choose(0,p));CHECK(m.choose(0,p));
    CHECK(m.confirm(p)==Merchant::Purchase::Bought);m.back();CHECK(m.leave(p));CHECK(m.state()==31);
    finish(m,p,2);CHECK(p.flag(71010075));
    CHECK(m.open(p));finish(m,p,3);CHECK(m.choose(0,p));CHECK(m.choose(1,p));
    CHECK(m.confirm(p)==Merchant::Purchase::Bought);m.back();CHECK(m.leave(p));CHECK(m.state()==47);
    finish(m,p,3);CHECK(!p.flag(71010075));
    CHECK(p.setFlag(11016100,false));CHECK(m.open(p));CHECK(m.state()==41);finish(m,p,5);
    CHECK(p.setFlag(11016100,false));CHECK(p.setFlag(11400200));m.close();CHECK(m.open(p));
    CHECK(m.state()==43);finish(m,p,5);CHECK(p.flag(71010072));
    CHECK(m.choose(1,p));CHECK(m.state()==73);finish(m,p,5);CHECK(p.flag(71010089));
    CHECK(p.setFlag(11010700));CHECK(m.choose(1,p));CHECK(m.state()==57);finish(m,p,5);
    CHECK(p.flag(71010086)&&p.flag(11016101));
}
static void banks(const char* root) {
    OscarDialogueBank bank;
    for(const auto& binding:male_merchant_source::kTalkBanks) {
        const auto path=std::string(root)+"/merchant-talk-"+std::to_string(binding.bank)+".odlg";
        CHECK(bank.loadFile(path.c_str()));CHECK(bank.lineCount(binding.state)==binding.lines);
        for(unsigned i=0;i<binding.lines;++i)CHECK(bank.line(binding.state,i)&&bank.line(binding.state,i)->voice_id);
    }
    CHECK(bank.loadFile((std::string(root)+"/merchant-items.odlg").c_str()));
    CHECK(bank.lineCount(1000)==34);
    for(unsigned i=0;i<34;++i)CHECK(bank.line(1000,i)->message_id==male_merchant_source::kShop[i].item);
    MerchantText text;
    for(const auto& binding:male_merchant_source::kTalkBanks) {
        CHECK(text.select(male_merchant_source::kProfile,root,binding.state));
        CHECK(text.lineCount(binding.state)==binding.lines);
        const auto* first=text.line(binding.state,0);CHECK(first&&first->voice_id);
        CHECK(text.select(male_merchant_source::kProfile,root,binding.state));
        CHECK(first==text.line(binding.state,0)); // Redraw retains the current bank.
        CHECK(text.select(male_merchant_source::kProfile,root,1000));
        CHECK(text.lineCount(1000)==34);
    }
    CHECK(!text.select(male_merchant_source::kProfile,"/missing-merchant-root",1000));
    CHECK(!text.line(1000,0));
    CHECK(text.select(male_merchant_source::kProfile,root,29));
    CHECK(!text.select(male_merchant_source::kProfile,root,UINT16_MAX));
    CHECK(!text.line(29,0));
    const std::string too_long(260,'x');
    CHECK(!text.select(male_merchant_source::kProfile,too_long.c_str(),29));
    text.clear();CHECK(!text.lineCount(29));
}
static void receipts() {
    auto p=fresh(1001);Merchant m(male_merchant_source::kProfile);
    CHECK(!m.takeLineChange());CHECK(m.open(p));CHECK(m.takeLineChange());CHECK(!m.takeLineChange());
    CHECK(!m.advance(p,0));CHECK(!m.takeLineChange());
    CHECK(m.advance(p,5));CHECK(m.takeLineChange());CHECK(!m.takeLineChange());
    for(unsigned i=1;i<5;++i){CHECK(m.advance(p,5));CHECK(m.takeLineChange());}
    CHECK(m.stage()==Merchant::Stage::Menu);CHECK(m.choose(0,p));CHECK(!m.takeLineChange());
    m.page(1);m.page(-1);CHECK(!m.takeLineChange());
    CHECK(m.choose(1,p));m.adjust(1);CHECK(!m.takeLineChange());
    CHECK(m.acceptInput(42));CHECK(m.confirm(p)==Merchant::Purchase::Bought);
    const auto committed=save(p);
    CHECK(!m.acceptInput(42));CHECK(!m.acceptInput(41));CHECK(save(p)==committed);
    CHECK(m.stage()==Merchant::Stage::Shop);CHECK(!m.takeLineChange());
    m.back();CHECK(m.leave(p));CHECK(m.takeLineChange());CHECK(!m.takeLineChange());
    m.close();CHECK(m.takeLineChange());m.close();CHECK(!m.takeLineChange());
    CHECK(!m.acceptInput(42));CHECK(m.open(p));CHECK(m.takeLineChange());
    CHECK(p.setFlag(1401));CHECK(!m.advance(p,3));CHECK(!m.active());CHECK(m.takeLineChange());
    Merchant wrap(male_merchant_source::kProfile);
    CHECK(wrap.acceptInput(UINT32_MAX));CHECK(wrap.acceptInput(0));CHECK(!wrap.acceptInput(UINT32_MAX));
    CHECK(wrap.acceptInput(1));CHECK(!wrap.acceptInput(1));
}
static void geometry() {
    using ds::Vec3;
    const auto front=TalkGeometry::sample({},Vec3(0,0,-2),0);
    CHECK(front.valid && front.distance==2 && front.metric==0);
    CHECK(front.within(2,45));CHECK(!front.within(1.999f,45));
    CHECK(!TalkGeometry::sample({},Vec3(0,0,-2),3.14159265f).within(2,45));
    CHECK(TalkGeometry::sample({},Vec3(std::sqrt(3.0f),0,-1),0).within(2,45)); // actual60deg
    CHECK(!TalkGeometry::sample({},Vec3(1,0,0),0).within(2,45));
    CHECK(TalkGeometry::sample({},Vec3(0,1,0),0).metric==0); // vertical substitution
    CHECK(std::fabs(TalkGeometry::sample({},Vec3(0,1,-1),0).metric+11.8663406f)<.00002f);
    CHECK(TalkGeometry::sample({},Vec3{},0).metric==talk_geometry_source::kMetricScale);
    CHECK(!TalkGeometry::sample({},Vec3{},0).within(2,45));
    const float boundary=1-45/talk_geometry_source::kMetricScale;
    for(float cosine:{boundary-.0001f,boundary+.0001f}) {
        const auto g=TalkGeometry::sample({},Vec3(std::sqrt(1-cosine*cosine),0,-cosine),0);
        CHECK(g.within(2,45)==(cosine>boundary));
    }
    const float nan=std::numeric_limits<float>::quiet_NaN(),inf=std::numeric_limits<float>::infinity();
    for(float bad:{nan,inf,-inf}) {
        CHECK(!TalkGeometry::sample(Vec3(bad,0,0),{},0).valid);
        CHECK(!TalkGeometry::sample({},Vec3(0,bad,0),0).valid);
        CHECK(!TalkGeometry::sample({},Vec3(0,0,-1),bad).valid);
        CHECK(!front.within(bad,45));CHECK(!front.within(2,bad));
    }
    CHECK(!TalkGeometry::sample({},Vec3(1e30f,0,0),0).valid);
}
int main(int argc,char** argv) {
    if(argc!=2)return 2;
    profiles();stockAndFailure();dialogue();banks(argv[1]);receipts();geometry();
    std::printf("Shared merchants: %u checks, %u failures\n",checks,failures);
    return failures?1:0;
}
