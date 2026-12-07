#pragma once
#include "firelink_encounter_tables.h"
#include "talk_geometry_source.h"

namespace ds::gameplay {
// Keep the existing generated shop-row ABI and saved stock keys.
using MerchantShopItem = firelink_encounter::ShopItem;
struct MerchantFlag { uint32_t id=0; bool enabled=false; };
struct MerchantDialogueRule { uint16_t state; MerchantFlag conditions[3]; };
struct MerchantDialogueEnd { uint16_t state; bool close; MerchantFlag changes[2]; };
// State0 is a fallback for an existing single-file profile. Sharded profiles
// list every state explicitly; a complete conversation always stays together.
struct MerchantTextAsset { uint16_t state; const char* file; };
struct MerchantProfile {
    uint32_t map,entity,hostile_flag,dead_flag;
    const char* speaker;
    const MerchantShopItem* items;
    unsigned item_count;
    // Null retains the existing female policy: goods99, equipment UINT32_MAX.
    const uint32_t* maximum_owned;
    const MerchantDialogueRule *greeting,*talk,*paid_leave,*unpaid_leave;
    unsigned greeting_count,talk_count,paid_leave_count,unpaid_leave_count;
    const MerchantDialogueEnd* endings;
    unsigned ending_count;
    const MerchantTextAsset* text_assets=nullptr;
    unsigned text_asset_count=0;
    const talk_geometry_source::Range* range=nullptr;
};
}
