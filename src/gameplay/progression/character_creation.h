#pragma once
#include "progression_state.h"
#include "../character/appearance_source_tables.h"
#include <cstring>

namespace ds::gameplay {
// Finite source-backed creation subset. UI-only camera/helmet state is never saved.
struct CharacterDraft {
    char name[17] = "Chosen Undead";
    uint16_t source_class = 3001;
    uint16_t gift_row = 2400;
    uint8_t hair = 0;
    uint16_t face = 1000;
};
struct CreationGift { uint16_t row; ItemKind kind; uint32_t id, count; const char* name; const char* effect; };
// Original CharaInitParam gift rows. Ring is equipped by the source row.
inline constexpr CreationGift kCreationGifts[] = {
    {2400,ItemKind::Goods,0,0,"None","Start without a gift."},
    {2401,ItemKind::Goods,240,3,"Divine Blessings","Three full cures of HP and ailments."},
    {2402,ItemKind::Goods,297,10,"Black Firebombs","Ten powerful throwing bombs."},
    {2403,ItemKind::Goods,501,1,"Twin Humanities","Restores HP and two Humanity."},
    {2404,ItemKind::Goods,371,1,"Binoculars","Look at distant places."},
    {2405,ItemKind::Goods,376,1,"Pendant","A trinket with no known effect."},
    {2406,ItemKind::Goods,2100,1,"Master Key","Opens any basic lock."},
    {2407,ItemKind::Accessory,111,1,"Tiny Being's Ring","Raises maximum HP by 5%."},
    {2408,ItemKind::Accessory,137,1,"Old Witch's Ring","Its use is unknown."},
};
inline bool creationNameValid(const char* name) {
    if(!name || !*name)return false;
    bool visible=false;
    for(unsigned i=0;i<17;++i) {
        const unsigned char c=name[i];
        if(!c)return visible;
        if(i==16 || !((c>='A'&&c<='Z')||(c>='a'&&c<='z')||(c>='0'&&c<='9')||c==' '||c=='-'||c=='\''))return false;
        visible|=c!=' ';
    }
    return false;
}
inline const CreationGift* creationGift(uint16_t row) {
    for(const auto& g:kCreationGifts)if(g.row==row)return &g;
    return nullptr;
}
inline bool creationDraftValid(const CharacterDraft& d) {
    return creation_source::profile(d.source_class) && d.hair<=1 && appearance_source::face(d.face) && creationNameValid(d.name) && creationGift(d.gift_row);
}
// Builds a fresh candidate, never mutates the currently loaded progression.
// Repeated confirmation rebuilds the candidate rather than accumulating gifts.
inline bool buildCreatedCharacter(const CharacterDraft& d,uint32_t seed,ProgressionState* out) {
    if(!out || !creationDraftValid(d))return false;
    ProgressionState p;p.newGame(seed);
    const auto& profile=*creation_source::profile(d.source_class);
    auto initial=p.snapshot();initial.source_class=profile.id;initial.stats.level=profile.level;
    for(unsigned i=0;i<8;++i)initial.stats.values[i]=profile.stats[i];
    if(!p.restore(initial))return false;
    if(!p.initializeKnightEquipment())return false; // legacy API name; profile-driven initial loadout
    // A caster class's spell (CharaInitParam item_01, a Magic id as goods) comes first, attuned
    // (equip_Spell_01); then the source starting utility goods, their online/return actions unsupported.
    if(profile.spell && (!p.add(profile.spell,1) || !p.attuneSpells(&profile.spell,1)))return false;
    if(profile.arrow && !p.add(inventoryKey(ItemKind::Weapon,profile.arrow),profile.arrow_count))return false;
    if(!p.add(103,1) || !p.add(117,1))return false;
    if(profile.extra_good && !p.add(profile.extra_good,1))return false;
    const auto& g=*creationGift(d.gift_row);
    // EquipParamGoods 2100 maxNum 1: a Thief who asks for the key they start with has one, not two.
    if(g.id && !(g.kind==ItemKind::Goods && g.id==profile.extra_good) && !p.add(inventoryKey(g.kind,g.id),g.count))return false;
    if(g.kind==ItemKind::Accessory && !p.equip(EquipmentSlot::Ring1,g.id))return false;
    auto s=p.snapshot();std::memcpy(s.character_name,d.name,sizeof(s.character_name));
    s.source_class=d.source_class;s.hair=d.hair;s.face=d.face;
    if(!p.restore(s))return false;
    *out=p;return true;
}
} // namespace ds::gameplay
