// HOST controller checks against a supplied bundle. No save file is opened.
#include "gameplay/combat/equipment_combat.h"
#include "gameplay/progression/female_merchant.h"
#include "gameplay/progression/firelink_events.h"
#include "gameplay/progression/level_up_service.h"
#include "gameplay/progression/oscar_controller.h"
#include "gameplay/progression/oscar_dialogue.h"
#include <cstdio>
#include <cstdlib>

using namespace ds::gameplay;
namespace {
unsigned checks;
#define CHECK(expr) do { ++checks; if (!(expr)) { \
    std::fprintf(stderr, "%d: %s failed\n", __LINE__, #expr); std::exit(1); } } while (0)

void reload(ProgressionState& state) {
    AsylumSaveData before{}, after{};
    before.progression = state.snapshot();
    uint8_t bytes[AsylumSaveCodec::kMaxEncodedBytes]{};
    const auto size = AsylumSaveCodec::encode(before, bytes, sizeof(bytes));
    CHECK(size && AsylumSaveCodec::decode(bytes, size, &after));
    state.newGame();
    CHECK(state.restore(after.progression));
}

void load(OscarDialogueBank& bank, const char* root, const char* name) {
    char path[4096];
    const int n = std::snprintf(path, sizeof(path), "%s/%s", root, name);
    CHECK(n > 0 && size_t(n) < sizeof(path));
    CHECK(bank.loadFile(path));
    std::printf("%s records=%u\n", name, unsigned(bank.count()));
}

template<class Step>
void lines(const OscarDialogueBank& bank, uint16_t state, Step next) {
    const auto count = bank.lineCount(state);
    CHECK(count > 0);
    for (uint16_t i = 0; i < count; ++i) {
        const auto* line = bank.line(state, i);
        CHECK(line && line->text_length);
        next(count);
    }
}

void oscarQuest(const OscarDialogueBank& bank) {
    ProgressionState p;
    p.newGame();
    CHECK(p.setFlag(1060) && p.setFlag(50000081) && p.setFlag(50001661));
    OscarController o;
    auto finish = [&]() {
        lines(bank, o.talkState(), [&](uint16_t n) { o.advance(p, n); });
    };
    CHECK(o.interact(p).action == OscarAction::Dialogue && o.talkState() == 10);
    finish();
    CHECK(o.awaitingChoice() && p.flag(71810050));
    CHECK(o.choose(p, 0).action == OscarAction::Accepted && o.talkState() == 21);
    finish();
    CHECK(p.flag(11810590) && p.quantity(201) == 5 && o.talkState() == 14);
    finish();
    CHECK(p.flag(11810591) && p.quantity(2012) == 1);
    finish();
    CHECK(!o.dialogueActive() && p.flag(71810053));
    reload(p);
    CHECK(o.interact(p).talk_state == 25);
    finish();
    CHECK(p.quantity(201) == 5 && p.quantity(2012) == 1);
    std::puts("Oscar accepted, gifts 201x5 + 2012x1, repeat after reload PASS");
}

void firelink(const OscarDialogueBank& bank) {
    ProgressionState p;
    p.newGame();
    p.enterMap(world_maps::Firelink);
    FirelinkEvents e;
    CHECK(e.interact(0, p));
    e.cancel();
    CHECK(!p.flag(71100026));
    auto talk = [&](int npc, uint32_t flag) {
        CHECK(e.interact(npc, p));
        lines(bank, e.bankState(), [&](uint16_t n) { CHECK(e.advance(p, n)); });
        CHECK(!e.talking() && p.flag(flag));
    };
    for (uint32_t flag = 71100026; flag <= 71100028; ++flag) talk(0, flag);
    CHECK(!e.interact(0, p)); // End of implemented branch.
    talk(1, 71020080);
    talk(2, 71020020);
    CHECK(e.collect(0, p) == ProgressionState::LotResult::Awarded);
    reload(p);
    CHECK(e.collect(0, p) == ProgressionState::LotResult::AlreadyAwarded);
    CHECK(p.flag(71100028) && p.flag(71020080) && p.flag(71020020));
    std::puts("Firelink 3 NPCs, cancel, 5 dialogue states, one-time treasure PASS");
}

void merchant(const OscarDialogueBank& bank) {
    ProgressionState p;
    p.newGame();
    p.enterMap(world_maps::Firelink);
    FemaleMerchant shop;
    using Purchase = FemaleMerchant::Purchase;
    CHECK(shop.open(p) && shop.state() == 27);
    lines(bank, shop.state(), [&](uint16_t n) { CHECK(shop.advance(p, n)); });
    CHECK(p.flag(71000030) && shop.choose(0));
    shop.page(2);
    CHECK(shop.choose(1) && shop.selected() == 7);
    shop.back();
    CHECK(shop.stage() == FemaleMerchant::Stage::Shop && !p.quantity(312));
    CHECK(shop.buy(7, p) == Purchase::NoSouls && shop.remaining(7, p) == 4);
    p.addSouls(20000);
    for (unsigned i = 1; i <= 4; ++i) {
        CHECK(shop.buy(7, p) == Purchase::Bought);
        reload(p);
        CHECK(p.quantity(312) == i && p.souls() == 20000 - 4000 * i);
        CHECK(shop.remaining(7, p) == 4 - i && p.flag(11017190) == (i == 4));
    }
    CHECK(shop.buy(7, p) == Purchase::SoldOut && p.souls() == 4000);
    shop.close();
    CHECK(shop.open(p) && shop.state() == 14);
    lines(bank, shop.state(), [&](uint16_t n) { CHECK(shop.advance(p, n)); });
    CHECK(p.flag(71000031));
    std::puts("Merchant 1207 cancel, no souls, 4 purchases with reload, sold out PASS");
}

void levelAndEquip() {
    ProgressionState p;
    p.newGame();
    CHECK(p.initializeKnightEquipment() && p.setFlag(kAsylumCompletionFlag));
    BonfireController().interact(1811960, p);
    LevelUpService level;
    using Result = LevelUpService::Result;
    auto prepare = [&]() {
        CHECK(level.begin(p, 1811960));
        CHECK(level.adjust(Attribute::Endurance, 1) == Result::Ready && level.cost() == 741);
    };
    prepare();
    CHECK(level.commit(p) == Result::InsufficientSouls);
    level.cancel();
    CHECK(p.add(400, 1) && p.consumeSoulItem(400) == 200 && !p.consumeSoulItem(400));
    p.addSouls(800);
    prepare();
    level.cancel();
    CHECK(p.souls() == 1000 && p.stats().maxStamina() == 91);
    prepare();
    p.addSouls(1);
    CHECK(level.commit(p) == Result::Stale);
    prepare();
    CHECK(level.commit(p) == Result::Applied && level.commit(p) == Result::Closed);
    CHECK(p.add(inventoryKey(ItemKind::Accessory, 100), 1));
    CHECK(p.equip(EquipmentSlot::Ring1, 100));
    reload(p);
    CHECK(p.souls() == 260 && p.stats().level == 6 && p.stats().maxStamina() == 93);
    CHECK(p.equipped(EquipmentSlot::Ring1) == 100 && equippedMaxLoad(p) == 76.5f);
    std::puts("Soul item, level 5 -> 6, stamina 91 -> 93, ring 100 after reload PASS");
}
}

int main(int argc, char** argv) {
    if (argc != 2) {
        std::fprintf(stderr, "usage: %s BUNDLE_ROOT\n", argv[0]);
        return 2;
    }
    OscarDialogueBank bank;
    load(bank, argv[1], "dialogue/oscar.odlg");
    oscarQuest(bank);
    load(bank, argv[1], "maps/m10_02_00_00/firelink.odlg");
    firelink(bank);
    load(bank, argv[1], "maps/m10_02_00_00/merchant.odlg");
    merchant(bank);
    levelAndEquip();
    std::printf("RPG checks=%u PASS\n", checks);
}
