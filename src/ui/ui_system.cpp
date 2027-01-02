#include "ui_system.h"
#include <cstring>
#include <algorithm>

#include <cstdlib>

#include "ui_layout.h"
#include "ui_original_views.h"
#include "ui_skin.h"
#include "ui_views.h"

namespace ds::ui {
namespace {

void* mallocAlloc(size_t bytes, void*) { return std::malloc(bytes); }
void mallocRelease(void* p, void*) { std::free(p); }

size_t align8(size_t n) { return (n + 7) & ~size_t(7); }

// Copies a C string into a fixed field and zero-fills the rest, so equal text compares equal.
void copyText(char* dst, size_t cap, const char* src) {
    size_t i = 0;
    if (src)
        for (; i + 1 < cap && src[i]; ++i) dst[i] = src[i];
    for (; i < cap; ++i) dst[i] = 0;
}

bool sameText(const char* a, const char* b, size_t cap) {
    for (size_t i = 0; i < cap; ++i) {
        if (a[i] != b[i]) return false;
        if (!a[i]) return true;
    }
    return true;
}

bool sameMeter(const Meter& a, const Meter& b) {
    return a.supported == b.supported && a.value == b.value && a.max == b.max;
}

Meter cleanMeter(const Meter& m) {
    Meter r;
    if (!m.supported || m.max <= 0) return r;  // a meter without a maximum is not shown
    r.supported = true;
    r.max = m.max;
    r.value = m.value < 0 ? 0 : (m.value > m.max ? m.max : m.value);
    return r;
}

bool validSpace(ItemSpace s) { return s == ItemSpace::Goods || s == ItemSpace::Weapon || s == ItemSpace::Armor || s == ItemSpace::Ring; }

bool sameInventory(const InventorySnapshot& a, const InventorySnapshot& b) {
    if (a.count != b.count) return false;
    for (uint32_t i = 0; i < a.count && i < InventorySnapshot::kMaxEntries; ++i)
        if (a.entries[i].item != b.entries[i].item || a.entries[i].quantity != b.entries[i].quantity) return false;
    return true;
}

bool sameEquipment(const EquipmentSnapshot& a, const EquipmentSnapshot& b) {
    for (int i = 0; i < kEquipSlotCount; ++i) {
        const EquipSlotState &x = a.slots[i], &y = b.slots[i];
        if (x.item != y.item || x.supported != y.supported || x.allowed_kind != y.allowed_kind || x.weapon_model != y.weapon_model ||
            !sameText(x.label, y.label, sizeof(x.label)))
            return false;
    }
    for (int i = 0; i < kQuickSlotCount; ++i)
        if (a.quick[i] != b.quick[i]) return false;
    if(a.active_right!=b.active_right || a.active_left!=b.active_left)return false;
    if(!sameText(a.load_summary,b.load_summary,sizeof(a.load_summary)))return false;
    for(unsigned i=0;i<3;++i)if(!sameText(a.details[i],b.details[i],sizeof(a.details[i])))return false;
    return a.quick_supported == b.quick_supported && a.quick_capacity == b.quick_capacity && a.active_quick == b.active_quick &&
           a.ranged==b.ranged && a.under_stats==b.under_stats && a.ranged_two_hands==b.ranged_two_hands &&
           a.crossbow_right==b.crossbow_right && a.crossbow_left==b.crossbow_left && a.two_hands==b.two_hands && a.can_two_hand==b.can_two_hand &&
           a.ammo==b.ammo && a.ammo_quantity==b.ammo_quantity &&
           a.ranged_attack==b.ranged_attack && a.spell==b.spell && a.spell_uses==b.spell_uses &&
           a.spell_max==b.spell_max && a.spell_count==b.spell_count;
}

bool sameHud(const HudState& a, const HudState& b) {
    if(a.precision_aim!=b.precision_aim)return false;
    if(a.enemy_count!=b.enemy_count)return false;
    for(unsigned i=0;i<a.enemy_count;++i) {
        const auto& x=a.enemies[i];const auto& y=b.enemies[i];
        if(x.entity!=y.entity||!sameMeter(x.hp,y.hp)||x.trail!=y.trail||x.damage!=y.damage||
           x.x!=y.x||x.y!=y.y||x.locked!=y.locked)return false;
    }
    if(a.projectile_count!=b.projectile_count)return false;
    for(unsigned i=0;i<a.projectile_count;++i)if(std::memcmp(&a.projectiles[i],&b.projectiles[i],sizeof(a.projectiles[i])))return false;
    if (a.recovery_visible != b.recovery_visible || a.recovery_x != b.recovery_x || a.recovery_y != b.recovery_y) return false;
    if (a.loot_visible != b.loot_visible || a.loot_x != b.loot_x || a.loot_y != b.loot_y) return false;
    if (!sameMeter(a.hp, b.hp) || !sameMeter(a.stamina, b.stamina)) return false;
    if (a.lock_on != b.lock_on || a.boss_visible != b.boss_visible) return false;
    if (a.lock_on && (a.lock_x != b.lock_x || a.lock_y != b.lock_y)) return false;
    if (a.boss_visible && (a.boss_hp != b.boss_hp || a.boss_hp_max != b.boss_hp_max ||
                           a.boss_trail!=b.boss_trail || a.boss_damage!=b.boss_damage ||
                           !sameText(a.boss_name, b.boss_name, sizeof(a.boss_name))))
        return false;
    if (a.boss2_visible != b.boss2_visible) return false;
    if (a.boss2_visible && (a.boss2_hp != b.boss2_hp || a.boss2_hp_max != b.boss2_hp_max ||
                            a.boss2_trail != b.boss2_trail || a.boss2_damage != b.boss2_damage ||
                            !sameText(a.boss2_name, b.boss2_name, sizeof(a.boss2_name))))
        return false;
    return true;
}

int categoryOrder(ItemCategory c) { return int(c); }

}  // namespace

bool filterAccepts(InvFilter f, ItemCategory c) {
    switch (f) {
        case InvFilter::All: return true;
        case InvFilter::Consumable: return c == ItemCategory::Consumable;
        case InvFilter::Key: return c == ItemCategory::Key;
        case InvFilter::Material: return c == ItemCategory::Material;
        case InvFilter::Weapon: return c == ItemCategory::Weapon || c == ItemCategory::Shield;
        case InvFilter::Armor: return c == ItemCategory::Armor;
        case InvFilter::Ring: return c == ItemCategory::Ring;
        default: return false;
    }
}

const char* filterLabel(InvFilter f) {
    static const char* const kLabels[kInvFilterCount] = {"All", "Use", "Key", "Mat", "Wpn", "Arm", "Ring"};
    return int(f) < kInvFilterCount ? kLabels[int(f)] : "?";
}

DualScreenUI::DualScreenUI() {
    lower_.attach({});
    upper_.attach({});
}

DualScreenUI::~DualScreenUI() { shutdown(); }

bool DualScreenUI::initialize(const UiConfig& config, const UiAllocator* allocator) {
    shutdown();
    if (!config.lower_cmds || !config.upper_cmds || config.lower_text < 64 || config.upper_text < 64 || !config.hits)
        return false;
    allocator_ = allocator ? *allocator : UiAllocator{mallocAlloc, mallocRelease, nullptr};
    if (!allocator_.alloc || !allocator_.release) return false;
    const size_t lower_cmds = align8(config.lower_cmds * sizeof(DrawCmd));
    const size_t upper_cmds = align8(config.upper_cmds * sizeof(DrawCmd));
    const size_t hits = align8(config.hits * sizeof(HitRegion));
    const size_t total = lower_cmds + upper_cmds + align8(config.lower_text) + align8(config.upper_text) + hits;
    void* block = allocator_.alloc(total, allocator_.user);
    if (!block) return false;

    stats_ = UiStats();
    stats_.allocations = 1;
    stats_.allocated_bytes = uint32_t(total);
    uint8_t* p = static_cast<uint8_t*>(block);
    UiDrawList::Storage lower{}, upper{};
    lower.cmds = reinterpret_cast<DrawCmd*>(p), lower.cmd_capacity = config.lower_cmds, p += lower_cmds;
    upper.cmds = reinterpret_cast<DrawCmd*>(p), upper.cmd_capacity = config.upper_cmds, p += upper_cmds;
    lower.hits = reinterpret_cast<HitRegion*>(p), lower.hit_capacity = config.hits, p += hits;
    lower.text = reinterpret_cast<char*>(p), lower.text_capacity = config.lower_text, p += align8(config.lower_text);
    upper.text = reinterpret_cast<char*>(p), upper.text_capacity = config.upper_text;
    lower_.attach(lower);
    upper_.attach(upper);  // the upper screen has no touch regions

    block_ = block;
    model_ = UiModel();
    model_.catalog = config.catalog ? config.catalog : &gameItemCatalog();
    applyPresentation(config.skin, config.hud_layout);
    raw_inventory_.count = 0;  // matches the empty model inventory
    lower_rev_ = upper_rev_ = 1;
    lower_built_ = upper_built_ = 0;
    action_head_ = action_count_ = action_serial_ = 0;
    latched_ = 0;
    return true;
}

void DualScreenUI::shutdown() {
    if (!block_) return;
    allocator_.release(block_, allocator_.user);
    block_ = nullptr;
    lower_.attach({});
    upper_.attach({});
    action_head_ = action_count_ = 0;
    latched_ = 0;
    model_.catalog = nullptr;
}

// --- snapshots ---------------------------------------------------------------------------------

void DualScreenUI::setPlayerStatus(const PlayerStatusSnapshot& in) {
    if (!initialized()) return;
    PlayerStatusSnapshot s;
    s.hp = cleanMeter(in.hp);
    s.stamina = cleanMeter(in.stamina);
    s.ailment_buildup=cleanMeter(in.ailment_buildup);
    s.ailment_kind=in.ailment_kind&3;s.ailments_active=in.ailments_active&15;
    s.level = cleanMeter(in.level);
    s.souls = cleanMeter(in.souls);
    s.humanity = cleanMeter(in.humanity);
    s.form_supported=in.form_supported;s.human=in.form_supported && in.human;
    s.activity = in.activity <= PlayerActivity::Unknown ? in.activity : PlayerActivity::Unknown;
    s.action = s.activity==PlayerActivity::Acting && in.action<=PlayerAction::BonfireExit ? in.action : PlayerAction::None;
    s.guarding = in.guarding;
    s.locked_on = in.locked_on;
    s.cutscene = in.cutscene;
    copyText(s.context_hint, sizeof(s.context_hint), in.context_hint);
    copyText(s.location, sizeof(s.location), in.location);
    copyText(s.character_name,sizeof(s.character_name),in.character_name);

    const PlayerStatusSnapshot& o = model_.status;
    const bool ailments_changed=!sameMeter(s.ailment_buildup,o.ailment_buildup) || s.ailment_kind!=o.ailment_kind ||
                                s.ailments_active!=o.ailments_active;
    const bool same = sameText(s.character_name,o.character_name,sizeof(s.character_name)) && sameMeter(s.hp, o.hp) && sameMeter(s.stamina, o.stamina) && sameMeter(s.level, o.level) &&
                      sameMeter(s.souls, o.souls) && sameMeter(s.humanity, o.humanity) &&
                      !ailments_changed &&
                      s.form_supported==o.form_supported && s.human==o.human &&
                      s.activity == o.activity && s.action == o.action && s.guarding == o.guarding &&
                      s.locked_on == o.locked_on && s.cutscene == o.cutscene && sameText(s.context_hint, o.context_hint, sizeof(s.context_hint)) &&
                      sameText(s.location, o.location, sizeof(s.location));
    if (same) return;
    const bool souls_changed = !sameMeter(s.souls, o.souls) || !sameMeter(s.humanity,o.humanity) ||
                               s.form_supported!=o.form_supported || s.human!=o.human;
    model_.status = s;
    ++stats_.snapshot_changes;
    lowerChanged();
    const bool low = s.hp.supported && s.hp.value > 0 && s.hp.value * 4 <= s.hp.max;
    if (low != model_.low_hp || souls_changed || ailments_changed) {
        model_.low_hp = low;
        upperChanged();
    }
}

void DualScreenUI::setInventory(const InventorySnapshot& in) {
    if (!initialized()) return;
    // The usual case, every frame: the same input as last time. Nothing to validate, sort or compare.
    if (sameInventory(in, raw_inventory_)) return;
    raw_inventory_.count = in.count;
    for (uint32_t i = 0; i < in.count && i < InventorySnapshot::kMaxEntries; ++i) raw_inventory_.entries[i] = in.entries[i];
    InventorySnapshot clean;
    uint8_t order[InventorySnapshot::kMaxEntries];  // clean's category ranks
    uint32_t rejected = 0;
    const uint32_t n = in.count < InventorySnapshot::kMaxEntries ? in.count : InventorySnapshot::kMaxEntries;
    if (in.count > n) rejected += in.count - n;
    for (uint32_t i = 0; i < n; ++i) {
        const InventoryEntry& e = in.entries[i];
        const int cat = categoryOrder(categoryOf(model_.catalog, e.item));
        // Sorted by category order, then id, then id space (only when something changed).
        const auto before = [&](uint32_t k) {
            const ItemRef& p = clean.entries[k].item;
            return order[k] != cat ? order[k] < cat : p.id != e.item.id ? p.id < e.item.id : p.space < e.item.space;
        };
        uint32_t at = 0;
        for (uint32_t end = clean.count; at < end;) {
            const uint32_t mid = (at + end) / 2;
            if (before(mid)) at = mid + 1; else end = mid;
        }
        // A duplicate id: the first one wins.
        if (!validSpace(e.item.space) || e.item.id == 0 || e.quantity == 0 || (at < clean.count && clean.entries[at].item == e.item)) {
            ++rejected;
            continue;
        }
        std::memmove(clean.entries + at + 1, clean.entries + at, (clean.count - at) * sizeof(InventoryEntry));
        std::memmove(order + at + 1, order + at, clean.count - at);
        order[at] = uint8_t(cat);
        clean.entries[at] = {e.item, e.quantity};
        ++clean.count;
    }
    stats_.inventory_rejected = rejected;
    if (sameInventory(clean, model_.inventory)) return;
    model_.inventory = clean;
    ++stats_.snapshot_changes;
    rebuildFiltered();
    if (model_.popup == PopupKind::EquipPicker) openEquipPicker(model_.equip_cursor);  // refresh choices
    lowerChanged();
}

void DualScreenUI::setEquipment(const EquipmentSnapshot& in) {
    if (!initialized()) return;
    EquipmentSnapshot s;
    for (int i = 0; i < kEquipSlotCount; ++i) {
        s.slots[i].supported = in.slots[i].supported;
        s.slots[i].allowed_kind = in.slots[i].supported ? in.slots[i].allowed_kind & equipKindOfSlot(EquipSlot(i)) : 0;
        s.slots[i].item = in.slots[i].supported && validSpace(in.slots[i].item.space) ? in.slots[i].item : ItemRef();
        copyText(s.slots[i].label, sizeof(s.slots[i].label), in.slots[i].supported ? in.slots[i].label : nullptr);
        s.slots[i].weapon_model = in.slots[i].supported && !s.slots[i].item.valid() ? in.slots[i].weapon_model : 0;
    }
    s.active_right=in.active_right<2?in.active_right:0;s.active_left=in.active_left<2?in.active_left:0;
    copyText(s.load_summary,sizeof(s.load_summary),in.load_summary);
    for(unsigned i=0;i<3;++i)copyText(s.details[i],sizeof(s.details[i]),in.details[i]);
    s.quick_capacity = in.quick_supported ? (in.quick_capacity<kQuickSlotCount?in.quick_capacity:kQuickSlotCount) : 0;
    s.quick_supported = s.quick_capacity>0;
    for (int i = 0; i < kQuickSlotCount; ++i)
        s.quick[i] = i<s.quick_capacity && validSpace(in.quick[i].space) ? in.quick[i] : ItemRef();
    s.active_quick = s.quick_supported && in.active_quick < s.quick_capacity ? in.active_quick : 0;
    s.ranged=in.ranged;
    s.under_stats=in.ranged && in.under_stats;s.ranged_two_hands=in.ranged && in.ranged_two_hands;
    s.crossbow_right=in.ranged && in.crossbow_right;s.crossbow_left=in.ranged && in.crossbow_left;
    s.two_hands=in.two_hands;s.can_two_hand=in.can_two_hand;
    s.ammo=in.ranged && in.ammo.space==ItemSpace::Weapon?in.ammo:ItemRef();
    s.ammo_quantity=s.ammo.valid()?in.ammo_quantity:0;
    s.ranged_attack=s.ranged && in.ranged_attack>0?in.ranged_attack:0;
    if (validSpace(in.spell.space)) {
        s.spell = in.spell;
        s.spell_uses = in.spell_uses, s.spell_max = in.spell_max, s.spell_count = in.spell_count;
    }
    if (sameEquipment(s, model_.equipment)) return;
    model_.equipment = s;
    ++stats_.snapshot_changes;
    if (model_.popup == PopupKind::EquipPicker) openEquipPicker(model_.equip_cursor);
    lowerChanged();
}

void DualScreenUI::setHud(const HudState& in) {
    if (!initialized()) return;
    HudState h;
    h.precision_aim=in.precision_aim;
    for(unsigned i=0;i<in.projectile_count&&i<HudState::kProjectiles;++i) {
        const auto& p=in.projectiles[i];
        if(p.x0>=0&&p.x0<kTopWidth&&p.x1>=0&&p.x1<kTopWidth&&p.y0>=0&&p.y0<kTopHeight&&p.y1>=0&&p.y1<kTopHeight)
            h.projectiles[h.projectile_count++]=p;
    }
    h.recovery_visible = in.recovery_visible && in.recovery_x >= 0 && in.recovery_x < kTopWidth &&
                         in.recovery_y >= 0 && in.recovery_y < kTopHeight;
    h.recovery_x = in.recovery_x; h.recovery_y = in.recovery_y;
    h.loot_visible = in.loot_visible && in.loot_x >= 0 && in.loot_x < kTopWidth &&
                     in.loot_y >= 0 && in.loot_y < kTopHeight;
    h.loot_x = in.loot_x; h.loot_y = in.loot_y;
    h.hp = cleanMeter(in.hp);
    h.stamina = cleanMeter(in.stamina);
    for(unsigned i=0;i<in.enemy_count&&i<HudState::kMaxEnemyBars;++i) {
        auto e=in.enemies[i];e.hp=cleanMeter(e.hp);
        if(!e.hp.supported||!e.entity||e.x<22||e.x>kTopWidth-23||e.y<50||e.y>kTopHeight-16)continue;
        e.trail=std::max(e.hp.value,std::min(e.hp.max,e.trail));
        e.damage=std::clamp<int32_t>(e.damage,0,999999);
        h.enemies[h.enemy_count++]=e;
    }
    h.lock_on = in.lock_on && in.lock_x >= 0 && in.lock_x < kTopWidth && in.lock_y >= 0 && in.lock_y < kTopHeight;
    if (h.lock_on) h.lock_x = in.lock_x, h.lock_y = in.lock_y;
    h.boss_visible = in.boss_visible && in.boss_hp_max > 0;
    if (h.boss_visible) {
        h.boss_hp_max = in.boss_hp_max;
        h.boss_hp = in.boss_hp < 0 ? 0 : (in.boss_hp > in.boss_hp_max ? in.boss_hp_max : in.boss_hp);
        h.boss_trail=std::max(h.boss_hp,std::min(h.boss_hp_max,in.boss_trail));
        h.boss_damage=std::clamp<int32_t>(in.boss_damage,0,999999);
        copyText(h.boss_name, sizeof(h.boss_name), in.boss_name);
    }
    h.boss2_visible = in.boss2_visible && in.boss2_hp_max > 0;
    if (h.boss2_visible) {
        h.boss2_hp_max = in.boss2_hp_max;
        h.boss2_hp = in.boss2_hp < 0 ? 0 : (in.boss2_hp > in.boss2_hp_max ? in.boss2_hp_max : in.boss2_hp);
        h.boss2_trail = std::max(h.boss2_hp, std::min(h.boss2_hp_max, in.boss2_trail));
        h.boss2_damage = std::clamp<int32_t>(in.boss2_damage, 0, 999999);
        copyText(h.boss2_name, sizeof(h.boss2_name), in.boss2_name);
    }
    if (sameHud(h, model_.hud)) return;
    // The adapted dashboard shows the selected enemy's HP too. Keep the lower
    // screen's cached draw list current without rebuilding for world-pixel motion.
    auto selected=[](const HudState& hud)->const HudState::EnemyHealth* {
        for(unsigned i=0;i<hud.enemy_count;++i)if(hud.enemies[i].locked)return &hud.enemies[i];
        return nullptr;
    };
    const auto* old=selected(model_.hud);const auto* next=selected(h);
    if(bool(old)!=bool(next)||(old&&next&&(old->entity!=next->entity||!sameMeter(old->hp,next->hp)))||
       h.boss_visible!=model_.hud.boss_visible||h.boss_hp!=model_.hud.boss_hp)lowerChanged();
    model_.hud = h;
    upperChanged();
}

void DualScreenUI::setDialogue(const DialogueSnapshot& in) {
    if (!initialized()) return;
    DialogueSnapshot d;
    d.active = in.active;
    d.cancelable = in.cancelable;
    d.vertical_choices = in.vertical_choices;
    d.quantity_controls = in.quantity_controls;
    d.choice_count = in.choice_count > 3 ? 3 : in.choice_count;
    d.selected_choice = d.choice_count && in.selected_choice < d.choice_count ? in.selected_choice : 0;
    copyText(d.speaker, sizeof(d.speaker), in.speaker);
    copyText(d.text, sizeof(d.text), in.text);
    for (int i = 0; i < d.choice_count; ++i) copyText(d.choices[i], sizeof(d.choices[i]), in.choices[i]);
    const DialogueSnapshot& old = model_.dialogue;
    bool same = d.quantity_controls == old.quantity_controls && d.active == old.active && d.cancelable == old.cancelable && d.vertical_choices == old.vertical_choices && d.choice_count == old.choice_count &&
                d.selected_choice == old.selected_choice && sameText(d.speaker, old.speaker, sizeof(d.speaker)) &&
                sameText(d.text, old.text, sizeof(d.text));
    for (int i = 0; i < 3; ++i) same = same && sameText(d.choices[i], old.choices[i], sizeof(d.choices[i]));
    if (same) return;
    model_.dialogue = d;
    upperChanged(); // subtitles share the cached upper draw list, including close/skip
    if (d.active && model_.screen != UiScreen::Dashboard) closeMenu();
    ++stats_.snapshot_changes;
    lowerChanged();
}

void DualScreenUI::setGraphics(const GraphicsSnapshot& in) {
    if (!initialized()) return;
    GraphicsSnapshot g = in;
    if (g.upscaler >= kUpscalerCount) g.upscaler = kUpscalerOff;
    if (g.resolution >= kResolutionCount) g.resolution = kResolution80;
    if (g.contrast >= kContrastCount) g.contrast = 1;
    if (g == model_.graphics) return;
    model_.graphics = g;
    if (!g.supported) model_.system_cursor = kSystemQuit;
    if (model_.screen == UiScreen::System) lowerChanged();
}

void DualScreenUI::moveSystemCursor(int delta) {
    const int first = firstSystemRow(model_.graphics.supported);
    int row = int(model_.system_cursor) + delta;
    row = row < first ? first : (row >= kSystemRowCount ? kSystemRowCount - 1 : row);
    if (row == model_.system_cursor) return;
    model_.system_cursor = uint8_t(row);
    lowerChanged();
}

// Left/right (or A) on a graphics row: ask the runtime for the neighbouring value. The UI does not
// change model_.graphics itself; the next setGraphics shows what the renderer accepted.
void DualScreenUI::changeOption(int delta) {
    const GraphicsSnapshot& g = model_.graphics;
    if (!g.supported || !delta) return;
    if (model_.system_cursor == kSystemUpscaler) {
        emit(UIActionType::SetUpscaler, ItemRef(), uint8_t((g.upscaler + delta + kUpscalerCount) % kUpscalerCount));
    } else if (model_.system_cursor == kSystemResolution && g.upscaler != kUpscalerOff) {
        emit(UIActionType::SetResolution, ItemRef(),
             uint8_t((g.resolution + delta + kResolutionCount) % kResolutionCount));
    } else if (model_.system_cursor == kSystemContrast) {
        emit(UIActionType::SetContrast, ItemRef(), uint8_t((g.contrast + delta + kContrastCount) % kContrastCount));
    } else if (model_.system_cursor == kSystemCamera) {
        emit(UIActionType::SetCameraSpeed, ItemRef(),
             uint8_t((model_.camera_speed + (delta > 0 ? 1 : kCameraSpeedCount - 1)) % kCameraSpeedCount));
    } else if (model_.system_cursor == kSystemControls) {
        emit(UIActionType::SetControls, ItemRef(),
             uint8_t((model_.control_layout + delta + kControlLayoutCount) % kControlLayoutCount));
    }
}

void DualScreenUI::setControls(uint8_t layout, bool remastered) {
    if (!initialized() || layout >= kControlLayoutCount) return;
    if (layout == model_.control_layout && remastered == model_.remastered_controls) return;
    model_.control_layout = layout;
    model_.remastered_controls = remastered;
    lowerChanged();
}

void DualScreenUI::setCameraSpeed(uint8_t step) {
    if (!initialized() || step >= kCameraSpeedCount || step == model_.camera_speed) return;
    model_.camera_speed = step;
    lowerChanged();
}

void DualScreenUI::setLevelUp(const LevelUpSnapshot& snapshot) {
    if(!initialized())return;
    if(!model_.leveling.active && snapshot.active) {
        closeMenu();model_.level_cursor=0;model_.level_confirm=model_.level_yes=false;
    }
    if(!snapshot.active)model_.level_confirm=model_.level_yes=false;
    if(std::memcmp(&model_.leveling,&snapshot,sizeof(snapshot))==0)return;
    model_.leveling=snapshot;lowerChanged();
}

void DualScreenUI::setService(const ServiceSnapshot& snapshot) {
    if(!initialized())return;
    if(!model_.service.active && !snapshot.active)return;
    if(!model_.service.active && menuOpen())closeMenu();
    ServiceSnapshot next=snapshot;
    next.rows=std::min(next.rows,ServiceSnapshot::kRows);
    if(next.cursor>=next.rows)next.cursor=0;
    if(std::memcmp(&model_.service,&next,sizeof(next))==0)return;
    model_.service=next;lowerChanged();
}

void DualScreenUI::setDeathPresentation(bool active,uint8_t alpha,bool sacrifice) {
    if(!initialized())return;
    if(model_.death_active==active && model_.death_alpha==alpha && model_.death_sacrifice==sacrifice)return;
    model_.death_active=active;model_.death_alpha=alpha;model_.death_sacrifice=sacrifice;
    if(active){clearDialogue();closeMenu();action_count_=0;}
    upperChanged();lowerChanged();
}

void DualScreenUI::clearDialogue() {
    DialogueSnapshot d;
    setDialogue(d);
    setService({});
}

void DualScreenUI::postMessage(const char* text, float seconds, bool warning) {
    if (!initialized()) return;
    copyText(model_.message, sizeof(model_.message), text);
    model_.message_time = text && text[0] && seconds > 0 ? seconds : 0;
    model_.message_warning = warning;
    upperChanged();
}

void DualScreenUI::postItemMessage(ItemRef item, const char* suffix, float seconds) {
    if (!initialized() || !item.valid()) return;
    Line line;
    line.item(model_.catalog, item).add(suffix);
    postMessage(line.c_str(), seconds, false);
}

void DualScreenUI::postItemNotice(ItemRef item, uint32_t count, float seconds) {
    if (!initialized()) return;
    const bool show = item.valid() && validSpace(item.space) && count > 0 && seconds > 0;
    model_.notice_item = show ? item : ItemRef();
    model_.notice_count = show ? count : 0;
    model_.notice_time = show ? seconds : 0;
    if (show && !model_.skin) {  // the generic HUD has no notice: say it as a message
        Line line;
        line.item(model_.catalog, item);
        if (count > 1) line.add("  ").quantity(count);
        postMessage(line.c_str(), seconds, false);
        return;
    }
    upperChanged();
}

void DualScreenUI::queueItemNotice(ItemRef item, uint32_t count, float seconds) {
    if (model_.notice_time <= 0.0f) return postItemNotice(item, count, seconds);
    if (notice_count_ < kNotices) notices_[notice_count_++] = {item, count, seconds};
}

void DualScreenUI::applyPresentation(const UiSkin* skin, HudLayout layout) {
    UiModel& m = model_;
    m.skin = skin && skin->valid() ? skin : nullptr;
    m.hud_layout = layout == HudLayout::Adapted ? HudLayout::Adapted : HudLayout::Classic;
    m.list_rows = m.skin ? original::kListRows : layout::kListRows;
    m.popup_rows = m.skin ? original::kPopupRows : layout::kPopupRows;
    // Keep the cursors; bring the scroll positions back into range for the new page size.
    navigateList(0, m.filtered_count, m.list_rows, &m.inv_cursor, &m.inv_scroll);
    navigateList(0, kEquipRows, m.list_rows, &m.equip_cursor, &m.equip_scroll);
    navigateList(0, m.popup_count, m.popup_rows, &m.popup_cursor, &m.popup_scroll);
}

void DualScreenUI::setPresentation(const UiSkin* skin, HudLayout layout) {
    if (!initialized()) return;
    applyPresentation(skin, layout);
    lowerChanged();
    upperChanged();
}

// --- actions -----------------------------------------------------------------------------------

void DualScreenUI::emit(UIActionType type, ItemRef item, uint8_t slot) {
    if (action_count_ == kActionQueue) {
        ++stats_.actions_dropped;
        return;
    }
    UIAction& a = actions_[(action_head_ + action_count_) % kActionQueue];
    a.type = type;
    a.item = item;
    a.slot = slot;
    a.serial = ++action_serial_;
    ++action_count_;
    ++stats_.actions_emitted;
}

UIAction DualScreenUI::consumeAction() {
    if (!action_count_) return UIAction();
    UIAction a = actions_[action_head_];
    action_head_ = (action_head_ + 1) % kActionQueue;
    --action_count_;
    return a;
}

// --- navigation --------------------------------------------------------------------------------

uint32_t DualScreenUI::inputMask() const {
    if (!initialized()) return 0;
    if(model_.leveling.active)return kUiUp|kUiDown|kUiLeft|kUiRight|kUiConfirm|kUiBack|kUiMenu|latched_;
    if (model_.dialogue.active) return kUiUp | kUiDown | kUiConfirm | kUiBack | kUiMenu | latched_;
    if(model_.service.active)return kUiUp|kUiDown|kUiLeft|kUiRight|kUiConfirm|kUiBack|kUiMenu|latched_;
    uint32_t owned = kUiMenu;
    if (menuOpen())
        owned |= kUiUp | kUiDown | kUiLeft | kUiRight | kUiConfirm | kUiBack | kUiTabPrev | kUiTabNext;
    return owned | latched_;
}

void DualScreenUI::openMenu(UiScreen tab) {
    if (!initialized()) return;
    if (tab == UiScreen::Dashboard) tab = UiScreen::Inventory;
    if (model_.screen == tab && model_.popup == PopupKind::None) return;
    model_.popup = PopupKind::None;
    model_.quit_confirm=model_.quit_yes=false;
    if (tab == UiScreen::System) model_.system_cursor = firstSystemRow(model_.graphics.supported);
    model_.screen = tab;
    lowerChanged();
}

void DualScreenUI::closeMenu() {
    if (!initialized() || model_.screen == UiScreen::Dashboard) return;
    model_.popup = PopupKind::None;
    model_.screen = UiScreen::Dashboard;
    model_.quit_confirm=model_.quit_yes=false;
    lowerChanged();
}

void DualScreenUI::switchTab(int delta) {
    const int tab = (int(model_.screen) - 1 + delta + kMenuTabCount) % kMenuTabCount;
    openMenu(UiScreen(tab + 1));
}

void DualScreenUI::navigateList(int delta, int count, int rows, int* cursor, int* scroll) {
    if (count <= 0) {
        *cursor = 0, *scroll = 0;
        return;
    }
    int c = *cursor + delta;
    c = c < 0 ? 0 : (c >= count ? count - 1 : c);
    int s = *scroll;
    if (c < s) s = c;
    if (c >= s + rows) s = c - rows + 1;
    const int max_scroll = count > rows ? count - rows : 0;
    s = s < 0 ? 0 : (s > max_scroll ? max_scroll : s);
    if (c != *cursor || s != *scroll) lowerChanged();
    *cursor = c, *scroll = s;
}

void DualScreenUI::rebuildFiltered() {
    UiModel& m = model_;
    m.filtered_count = 0;
    for (uint32_t i = 0; i < m.inventory.count; ++i)
        if (filterAccepts(m.filter, categoryOf(m.catalog, m.inventory.entries[i].item)))
            m.filtered[m.filtered_count++] = uint16_t(i);
    int cursor = -1;
    for (int k = 0; k < m.filtered_count && cursor < 0; ++k)
        if (m.inventory.entries[m.filtered[k]].item == m.inv_selected) cursor = k;
    const ItemRef before = m.inv_selected;
    if (cursor < 0) cursor = m.inv_cursor;  // the selected item is gone: stay at the same row
    if (m.filtered_count == 0) {
        m.inv_cursor = m.inv_scroll = 0;
        m.inv_selected = ItemRef();
    } else {
        m.inv_cursor = cursor >= m.filtered_count ? m.filtered_count - 1 : (cursor < 0 ? 0 : cursor);
        m.inv_selected = m.inventory.entries[m.filtered[m.inv_cursor]].item;
        int scroll = m.inv_scroll;
        navigateList(0, m.filtered_count, model_.list_rows, &m.inv_cursor, &scroll);
        m.inv_scroll = scroll;
    }
    if (m.popup == PopupKind::ItemCommands && m.inv_selected != before) closePopup();  // its item is gone
}

void DualScreenUI::setFilter(InvFilter f) {
    if (f == model_.filter) return;
    model_.filter = f;
    model_.inv_scroll = 0;
    rebuildFiltered();
    lowerChanged();
}

void DualScreenUI::selectInventoryRow(int row) {
    UiModel& m = model_;
    if (row < 0 || row >= m.filtered_count) return;
    navigateList(row - m.inv_cursor, m.filtered_count, model_.list_rows, &m.inv_cursor, &m.inv_scroll);
    m.inv_selected = m.inventory.entries[m.filtered[m.inv_cursor]].item;
}

int DualScreenUI::firstSlotFor(const ItemInfo* info) const {
    if (!info || !(info->caps & kCapEquip)) return -1;
    int fallback = -1;
    for (int s = 0; s < kEquipSlotCount; ++s) {
        const EquipSlotState& st = model_.equipment.slots[s];
        const uint8_t kind=st.allowed_kind ? st.allowed_kind : equipKindOfSlot(EquipSlot(s));
        if (!st.supported || !(kind & info->equip_mask)) continue;
        if (!st.item.valid()) return s;
        if (fallback < 0) fallback = s;
    }
    return fallback;
}

int DualScreenUI::quickSlotFor() const {
    const EquipmentSnapshot& e = model_.equipment;
    if (!e.quick_supported) return -1;
    for (int q = 0; q < e.quick_capacity; ++q)
        if (!e.quick[q].valid()) return q;
    return e.active_quick;
}

void DualScreenUI::openItemCommands() {
    UiModel& m = model_;
    const InventoryEntry* e = m.selectedEntry();
    if (!e) return;
    const ItemInfo* info = m.catalog->find(e->item);
    m.popup_count = 0;
    auto add = [&](CommandKind k, int slot, bool quick) {
        PopupEntry& p = m.popup_entries[m.popup_count++];
        p.kind = k, p.item = e->item, p.slot = uint8_t(slot < 0 ? 0 : slot), p.quick = quick, p.enabled = slot >= 0;
    };
    if (info && (info->caps & kCapUse)) add(CommandKind::Use, 0, false);
    if (info && (info->caps & kCapAmmo)) add(CommandKind::Ammo, 0, false);
    if (info && (info->caps & kCapEquip)) add(CommandKind::Equip, firstSlotFor(info), false);
    if (info && (info->caps & kCapQuickSlot)) add(CommandKind::QuickSlot, quickSlotFor(), true);
    if (m.popup_count == 0) add(CommandKind::None, -1, false);  // "No actions"
    m.popup = PopupKind::ItemCommands;
    m.popup_cursor = 0;
    for (int i = 0; i < m.popup_count; ++i)
        if (m.popup_entries[i].enabled) {
            m.popup_cursor = i;
            break;
        }
    m.popup_scroll = 0;
    lowerChanged();
}

void DualScreenUI::openEquipPicker(int row) {
    UiModel& m = model_;
    if (row < 0 || row >= kEquipRows) return;
    const bool quick = row >= kEquipSlotCount;
    const int slot = quick ? row - kEquipSlotCount : row;
    const ItemRef current = quick ? m.equipment.quick[slot] : m.equipment.slots[slot].item;
    if (quick ? (!m.equipment.quick_supported || slot>=m.equipment.quick_capacity) : !m.equipment.slots[slot].supported) {
        if (m.popup == PopupKind::EquipPicker) closePopup();
        return;
    }
    // Keep the cursor on the same choice when the picker is refreshed by a snapshot change.
    const bool refresh = m.popup == PopupKind::EquipPicker;
    const ItemRef was = refresh && m.popup_cursor < m.popup_count ? m.popup_entries[m.popup_cursor].item : ItemRef();
    const CommandKind was_kind = refresh && m.popup_cursor < m.popup_count ? m.popup_entries[m.popup_cursor].kind : CommandKind::None;
    m.popup_count = 0;
    auto add = [&](CommandKind k, ItemRef item, bool enabled) {
        PopupEntry& p = m.popup_entries[m.popup_count++];
        p.kind = k, p.item = item, p.slot = uint8_t(slot), p.quick = quick, p.enabled = enabled;
    };
    if (current.valid()) add(CommandKind::Remove, current, true);
    if(!quick && slot<4 && current.valid() && unsigned(slot%2)!=(slot<2?m.equipment.active_right:m.equipment.active_left))
        add(CommandKind::Activate,current,true);
    const uint8_t kind = quick ? 0 : m.equipment.slots[slot].allowed_kind ?
        m.equipment.slots[slot].allowed_kind : equipKindOfSlot(EquipSlot(slot));
    for (uint32_t i = 0; i < m.inventory.count && m.popup_count < UiModel::kMaxPopup; ++i) {
        const ItemRef item = m.inventory.entries[i].item;
        const ItemInfo* info = m.catalog->find(item);
        if (!info) continue;
        const bool fits = quick ? (info->caps & kCapQuickSlot) != 0 : (info->caps & kCapEquip) && (info->equip_mask & kind);
        bool available=true;
        if(quick)for(unsigned q=0;q<m.equipment.quick_capacity;++q)
            if(q!=unsigned(slot) && m.equipment.quick[q]==item)available=false;
        if(!quick) {
            unsigned used=0;
            for(unsigned k=0;k<kEquipSlotCount;++k)if(k!=unsigned(slot) && m.equipment.slots[k].item==item)++used;
            available=used<m.inventory.entries[i].quantity && !(item.space==ItemSpace::Ring && used);
        }
        if (fits && available && item != current) add(CommandKind::Pick, item, true);
    }
    if (m.popup_count == 0) add(CommandKind::None, ItemRef(), false);  // "Nothing to equip"
    m.popup = PopupKind::EquipPicker;
    int cursor = 0;
    if (refresh)
        for (int i = 0; i < m.popup_count; ++i)
            if (m.popup_entries[i].kind == was_kind && m.popup_entries[i].item == was) cursor = i;
    m.popup_cursor = 0;
    m.popup_scroll = refresh ? m.popup_scroll : 0;
    navigateList(cursor, m.popup_count, model_.popup_rows, &m.popup_cursor, &m.popup_scroll);
    lowerChanged();
}

void DualScreenUI::closePopup() {
    if (model_.popup == PopupKind::None) return;
    model_.popup = PopupKind::None;
    model_.popup_count = 0;
    lowerChanged();
}

void DualScreenUI::runPopupEntry(int index) {
    UiModel& m = model_;
    if (index < 0 || index >= m.popup_count) return;
    const PopupEntry e = m.popup_entries[index];
    if (!e.enabled) return;
    switch (e.kind) {
        case CommandKind::Activate: emit(UIActionType::ActivateHandSlot,e.item,e.slot);break;
        case CommandKind::Use: emit(UIActionType::UseItem, e.item, 0); break;
        case CommandKind::Ammo: emit(UIActionType::SelectAmmo,e.item,0);break;
        case CommandKind::Equip: emit(UIActionType::EquipItem, e.item, e.slot); break;
        case CommandKind::QuickSlot: {
            m.popup=PopupKind::QuickAssign;m.popup_count=m.equipment.quick_capacity;
            m.popup_cursor=0;m.popup_scroll=0;
            for(unsigned q=0;q<m.equipment.quick_capacity;++q) {
                bool duplicate=false;
                for(unsigned j=0;j<m.equipment.quick_capacity;++j)duplicate|=j!=q && m.equipment.quick[j]==e.item;
                m.popup_entries[q]={CommandKind::Assign,e.item,uint8_t(q),true,!duplicate};
            }
            lowerChanged();return;
        }
        case CommandKind::Assign: emit(UIActionType::AssignQuickSlot,e.item,e.slot);break;
        case CommandKind::Pick:
            emit(e.quick ? UIActionType::AssignQuickSlot : UIActionType::EquipItem, e.item, e.slot);
            break;
        case CommandKind::Remove:
            if (e.quick) emit(UIActionType::AssignQuickSlot, ItemRef(), e.slot);
            else emit(UIActionType::UnequipItem, e.item, e.slot);
            break;
        default: return;
    }
    closePopup();
}

void DualScreenUI::pressConfirm() {
    UiModel& m = model_;
    if(m.quit_requested)return;
    if(m.screen==UiScreen::System) {
        if(!m.quit_confirm && m.system_cursor!=kSystemQuit){changeOption(1);return;}
        if(!m.quit_confirm){m.quit_confirm=true;m.quit_yes=false;}
        else if(!m.quit_yes)m.quit_confirm=false;
        else if(action_count_<kActionQueue){emit(UIActionType::QuitGame,ItemRef(),0);m.quit_requested=true;}
        lowerChanged();return;
    }
    if (m.popup != PopupKind::None) return runPopupEntry(m.popup_cursor);
    if (m.screen == UiScreen::Inventory) openItemCommands();
    else if (m.screen == UiScreen::Equipment) openEquipPicker(m.equip_cursor);
}

void DualScreenUI::pressBack() {
    if(model_.quit_confirm){model_.quit_confirm=model_.quit_yes=false;lowerChanged();}
    else if (model_.popup != PopupKind::None) closePopup();
    else closeMenu();
}

void DualScreenUI::touchLower(int x, int y) {
    ++stats_.touches;
    const UiDrawList& list = lowerScreen();  // hit regions of what is on screen now
    const HitRegion* hit = list.hitTest(x, y);
    if (!hit) {
        ++stats_.touches_ignored;
        return;
    }
    UiModel& m = model_;
    const int index = hit->index;
    if(m.quit_requested)return;
    if(m.quit_confirm && hit->kind!=HitKind::QuitChoice && hit->kind!=HitKind::CloseMenu)return;
    if(m.leveling.active)return; // modal owns touch; no hidden dashboard actions
    if (m.dialogue.active) {
        if (hit->kind == HitKind::DialogueAction && m.dialogue.quantity_controls && index>=3) {
            emit(index==3?UIActionType::DialogueLess:UIActionType::DialogueMore,ItemRef(),0);
            return;
        }
        if (hit->kind == HitKind::DialogueAction)
            emit(m.dialogue.choice_count ? UIActionType::DialogueChoice : UIActionType::DialogueAdvance,
                 ItemRef(), uint8_t(index));
        else if (hit->kind == HitKind::SwapHand) ++stats_.touches_ignored;  // drawn under the panel
        return;
    }
    if (m.service.active) {
        if (hit->kind == HitKind::ServiceRow) emit(UIActionType::ServicePick, ItemRef(), uint8_t(index));
        else if (hit->kind == HitKind::ServiceBack) emit(UIActionType::ServiceBack, ItemRef(), 0);
        else if (hit->kind == HitKind::ScrollUp) emit(UIActionType::ServiceMove, ItemRef(), kServicePageUp);
        else if (hit->kind == HitKind::ScrollDown) emit(UIActionType::ServiceMove, ItemRef(), kServicePageDown);
        return;
    }
    switch (hit->kind) {
        case HitKind::OpenMenu:
        case HitKind::Tab: openMenu(UiScreen(1 + index % kMenuTabCount)); break;
        case HitKind::CloseMenu: if(m.quit_confirm)pressBack();else closeMenu();break;
        case HitKind::QuitGame:
            if(m.screen==UiScreen::System){if(m.system_cursor!=kSystemQuit){m.system_cursor=kSystemQuit;lowerChanged();}pressConfirm();}
            break;
        case HitKind::SystemRow:
        case HitKind::OptionPrev:
        case HitKind::OptionNext:
            if(m.screen!=UiScreen::System || index>=kSystemQuit || !m.graphics.supported)break;
            if(m.system_cursor!=index){m.system_cursor=uint8_t(index);lowerChanged();}
            if(hit->kind!=HitKind::SystemRow)changeOption(hit->kind==HitKind::OptionNext?1:-1);
            break;
        case HitKind::QuitChoice:
            if(m.quit_confirm){m.quit_yes=index==1;pressConfirm();}
            break;
        case HitKind::Category:
            if (index < kInvFilterCount) setFilter(InvFilter(index));
            break;
        case HitKind::ListRow:
            if (index == m.inv_cursor) openItemCommands();  // a second tap on the selected row opens it
            else selectInventoryRow(index);
            break;
        case HitKind::EquipRow:
            if (index == m.equip_cursor) openEquipPicker(index);
            else navigateList(index - m.equip_cursor, kEquipRows, model_.list_rows, &m.equip_cursor, &m.equip_scroll);
            break;
        case HitKind::ScrollUp:
        case HitKind::ScrollDown: {
            const int page = hit->kind == HitKind::ScrollUp ? -1 : 1;
            if (index == 1) {
                navigateList(page * model_.popup_rows, m.popup_count, model_.popup_rows, &m.popup_cursor, &m.popup_scroll);
            } else if (m.screen == UiScreen::Inventory) {
                navigateList(page * model_.list_rows, m.filtered_count, model_.list_rows, &m.inv_cursor, &m.inv_scroll);
                if (m.filtered_count) m.inv_selected = m.inventory.entries[m.filtered[m.inv_cursor]].item;
            } else if (m.screen == UiScreen::Equipment) {
                navigateList(page * model_.list_rows, kEquipRows, model_.list_rows, &m.equip_cursor, &m.equip_scroll);
            }
            break;
        }
        case HitKind::Command:
            if (index != m.popup_cursor) navigateList(index - m.popup_cursor, m.popup_count, model_.popup_rows,
                                                      &m.popup_cursor, &m.popup_scroll);
            runPopupEntry(index);
            break;
        case HitKind::PopupBackground: closePopup(); break;
        case HitKind::QuickSlot:
            if (index < m.equipment.quick_capacity && m.equipment.quick_supported && m.equipment.quick[index].valid())
                emit(UIActionType::SelectItem, m.equipment.quick[index], uint8_t(index));
            break;
        case HitKind::SwapHand: {
            // The hand's other slot (RH1<->RH2, LH1<->LH2). Refused, as the equipment picker's Activate
            // and changePlayerEquipment refuse it: an empty or unsupported other slot, death, a
            // cutscene, and the player states other than standing or walking (Climbing included).
            if (index == 2) {  // the spell row (spellRow): next attuned spell, outside menus and death
                if (m.screen != UiScreen::Dashboard || m.death_active || m.status.cutscene || m.equipment.spell_count < 2)
                    ++stats_.touches_ignored;
                else emit(UIActionType::CycleSpell, ItemRef(), 0);
                break;
            }
            if (index == 3) {  // the grip; the gameplay waits for the end of the current action, as for the buttons
                if (m.screen != UiScreen::Dashboard || m.death_active || m.status.cutscene ||
                    (m.status.hp.supported && m.status.hp.value <= 0) || !m.equipment.can_two_hand)
                    ++stats_.touches_ignored;
                else emit(UIActionType::SwitchGrip, ItemRef(), 0);
                break;
            }
            const bool left = index == 1;
            const unsigned active = left ? m.equipment.active_left : m.equipment.active_right;
            const int target = (left ? int(EquipSlot::LeftHand1) : int(EquipSlot::RightHand1)) + (active ? 0 : 1);
            const PlayerActivity act = m.status.activity;
            const bool busy = act == PlayerActivity::Dead || act == PlayerActivity::Climbing ||
                              act == PlayerActivity::Rolling || act == PlayerActivity::Staggered ||
                              act == PlayerActivity::Jumping || act == PlayerActivity::Acting;
            const EquipSlotState& to = m.equipment.slots[target];
            if (index > 1 || m.screen != UiScreen::Dashboard || busy || m.death_active || m.status.cutscene ||
                (m.status.hp.supported && m.status.hp.value <= 0) || !to.supported || !to.item.valid()) {
                ++stats_.touches_ignored;
                break;
            }
            emit(UIActionType::ActivateHandSlot, ItemRef(), uint8_t(target));
            break;
        }
        default: ++stats_.touches_ignored; break;
    }
}

void DualScreenUI::update(const UIInput& in, float dt) {
    ++stats_.updates;
    if (!initialized()) return;
    if (!(dt >= 0.0f) || dt > 1.0f) dt = 0.0f;
    if (model_.message_time > 0.0f) {
        model_.message_time -= dt;
        if (model_.message_time <= 0.0f) {
            model_.message_time = 0.0f;
            model_.message[0] = 0;
            upperChanged();
        }
    }
    if (model_.notice_time > 0.0f) {
        model_.notice_time -= dt;
        if (model_.notice_time <= 0.0f) {
            model_.notice_time = 0.0f;
            model_.notice_item = ItemRef();
            model_.notice_count = 0;
            upperChanged();
            if (notice_count_) {
                const Notice next = notices_[0];
                std::memmove(notices_, notices_ + 1, --notice_count_ * sizeof(Notice));
                postItemNotice(next.item, next.count, next.seconds);
            }
        }
    }
    if(model_.death_active || model_.quit_requested)return; // no stale actions after death/confirmed exit
    latched_ &= in.held;
    const uint32_t owned_before = inputMask();
    const uint32_t p = in.pressed;
    UiModel& m = model_;
    if(m.leveling.active) {
        const int dy=((p&kUiDown)?1:0)-((p&kUiUp)?1:0);
        const int dx=((p&kUiRight)?1:0)-((p&kUiLeft)?1:0);
        if(m.level_confirm) {
            if(dx||dy){m.level_yes=!m.level_yes;lowerChanged();}
            if(p&kUiBack){m.level_confirm=false;lowerChanged();}
            else if(p&kUiConfirm){if(m.level_yes)emit(UIActionType::LevelConfirm,ItemRef(),0);m.level_confirm=false;lowerChanged();}
        } else {
            if(dy){m.level_cursor=uint8_t((int(m.level_cursor)+dy+9)%9);lowerChanged();}
            if(p&kUiBack)emit(UIActionType::LevelCancel,ItemRef(),0);
            else if((p&kUiConfirm) && m.leveling.cost && m.leveling.affordable){m.level_confirm=true;m.level_yes=false;lowerChanged();}
            else if(dx && m.level_cursor<8)emit(dx>0?UIActionType::LevelIncrease:UIActionType::LevelDecrease,ItemRef(),m.level_cursor);
        }
    } else if (m.dialogue.active) {
        if(m.dialogue.quantity_controls && (p&(kUiLeft|kUiRight)))
            emit((p&kUiRight)?UIActionType::DialogueMore:UIActionType::DialogueLess,ItemRef(),0);
        const int dy = ((p & kUiDown) ? 1 : 0) - ((p & kUiUp) ? 1 : 0);
        if (m.dialogue.choice_count > 1 && dy) {
            m.dialogue.selected_choice = uint8_t((int(m.dialogue.selected_choice) + dy + m.dialogue.choice_count) %
                                                 m.dialogue.choice_count);
            lowerChanged();
        }
        if (p & kUiConfirm) {
            emit(m.dialogue.choice_count ? UIActionType::DialogueChoice : UIActionType::DialogueAdvance,
                 ItemRef(), m.dialogue.selected_choice);
        } else if ((p & kUiBack) && m.dialogue.cancelable) {
            emit(UIActionType::DialogueCancel, ItemRef(), 0);
        }
    } else if (m.service.active) {
        if (p & kUiBack) emit(UIActionType::ServiceBack, ItemRef(), 0);
        else if (p & kUiConfirm) emit(UIActionType::ServicePick, ItemRef(), m.service.cursor);
        else if (p & (kUiUp | kUiDown)) emit(UIActionType::ServiceMove, ItemRef(), p & kUiUp ? kServiceUp : kServiceDown);
        else if (p & (kUiLeft | kUiRight)) emit(UIActionType::ServiceMove, ItemRef(), p & kUiLeft ? kServicePageUp : kServicePageDown);
    } else if(m.quit_confirm) {
        if(p&(kUiLeft|kUiRight|kUiUp|kUiDown)) {
            if(p&kUiLeft)m.quit_yes=true;
            else if(p&kUiRight)m.quit_yes=false;
            else m.quit_yes=!m.quit_yes;
            lowerChanged();
        }
        if(p&(kUiBack|kUiMenu))pressBack();
        else if(p&kUiConfirm)pressConfirm();
    } else if (p & kUiMenu) {
        if (menuOpen()) closeMenu();
        else openMenu(UiScreen::Inventory);
    } else if (menuOpen()) {
        if (p & kUiTabPrev) switchTab(-1);
        if (p & kUiTabNext) switchTab(1);
        const int dy = ((p & kUiDown) ? 1 : 0) - ((p & kUiUp) ? 1 : 0);
        const int dx = ((p & kUiRight) ? 1 : 0) - ((p & kUiLeft) ? 1 : 0);
        if (m.popup != PopupKind::None) {
            if (dy) navigateList(dy, m.popup_count, model_.popup_rows, &m.popup_cursor, &m.popup_scroll);
        } else if (m.screen == UiScreen::Inventory) {
            if (dy && m.filtered_count) {
                navigateList(dy, m.filtered_count, model_.list_rows, &m.inv_cursor, &m.inv_scroll);
                m.inv_selected = m.inventory.entries[m.filtered[m.inv_cursor]].item;
            }
            if (dx) setFilter(InvFilter((int(m.filter) + dx + kInvFilterCount) % kInvFilterCount));
        } else if (m.screen == UiScreen::Equipment) {
            if (dy) navigateList(dy, kEquipRows, model_.list_rows, &m.equip_cursor, &m.equip_scroll);
        } else if (m.screen == UiScreen::System) {
            if (dy) moveSystemCursor(dy);
            if (dx) changeOption(dx);
        }
        if (p & kUiConfirm) pressConfirm();
        if (p & kUiBack) pressBack();
    }
    if (in.touch_pressed) touchLower(in.touch_x, in.touch_y);
    latched_ |= p & (owned_before | inputMask());
}

// --- draw lists --------------------------------------------------------------------------------

const UiDrawList& DualScreenUI::lowerScreen() {
    if (!initialized() || lower_built_ == lower_rev_) return lower_;
    lower_.clear();
    if (!model_.leveling.active && model_.dialogue.active && model_.dialogue.vertical_choices) {
        // Full-screen merchant modal: translucent source skin must not reveal
        // dashboard text, icons or hidden hit regions underneath it.
        lower_.rect(0,0,kBottomWidth,kBottomHeight,rgba(0,0,0));
    } else if (model_.leveling.active) {
        // This is a full-screen modal: do not build hidden inventory hit regions or quads.
        original::buildLevelUp(model_, lower_);
    } else if (model_.service.active && !model_.dialogue.active) {
        original::buildService(model_, lower_);
    } else if (model_.skin) {
        original::buildLower(model_, *model_.skin, lower_);
    } else {
        switch (model_.screen) {
            case UiScreen::Dashboard: buildDashboard(model_, lower_); break;
            case UiScreen::Inventory: buildInventory(model_, lower_); break;
            case UiScreen::Equipment: buildEquipment(model_, lower_); break;
            case UiScreen::Status: buildStatus(model_, lower_); break;
            case UiScreen::System: buildSystem(model_, lower_); break;
        }
        if (model_.screen != UiScreen::Dashboard) {
            buildMenuHeader(model_, lower_);
            if (model_.popup != PopupKind::None) buildPopup(model_, lower_);
        }
    }
    if (!model_.leveling.active && model_.dialogue.active) {
        if (model_.skin) original::buildDialoguePanel(model_.dialogue, *model_.skin, lower_);
        else buildDialoguePanel(model_.dialogue, lower_);
    }
    if (lower_.overflowed()) ++stats_.overflows;
    ++stats_.lower_builds;
    lower_built_ = lower_rev_;
    return lower_;
}

const UiDrawList& DualScreenUI::upperHud() {
    if (!initialized() || upper_built_ == upper_rev_) return upper_;
    upper_.clear();
    if (model_.skin) original::buildHud(model_, *model_.skin, upper_);
    else buildHud(model_, upper_);
    if(model_.skin && model_.dialogue.active && !model_.dialogue.vertical_choices && !model_.death_active) {
        const auto& skin=*model_.skin;
        const char* lines[3]{};int lengths[3]{};bool truncated=false;
        const int rows=wrapSkinText(skin,SkinFont::Small,model_.dialogue.text,368,3,lines,lengths,&truncated);
        upper_.sprite(8,178,384,54,skin.spriteIndex(SkinSprite::MsgBox),rgba(255,255,255));
        for(int i=0;i<rows;++i)upper_.skinTextSpan(skin,SkinFont::Small,16,188+i*12,lines[i],lengths[i],
                                                 rgba(240,230,210),truncated&&i==rows-1);
    }
    if(model_.death_active && model_.skin && model_.death_alpha)
        upper_.sprite(0,96,400,60,model_.skin->spriteIndex(model_.death_sacrifice?SkinSprite::SacrificeBanner:SkinSprite::DeathBanner),
                      rgba(255,255,255,model_.death_alpha));
    if (upper_.overflowed()) ++stats_.overflows;
    ++stats_.upper_builds;
    upper_built_ = upper_rev_;
    return upper_;
}

}  // namespace ds::ui
