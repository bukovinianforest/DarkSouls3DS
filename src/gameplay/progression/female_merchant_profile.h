#pragma once
#include "merchant_profile.h"
#include "world_maps.h"

namespace ds::gameplay::female_merchant_profile {
constexpr MerchantDialogueRule kGreeting[]={ {14,{{71000030,true}}},{27,{}} };
constexpr MerchantDialogueRule kTalk[]={ {52,{}} };
constexpr MerchantDialogueRule kPaid[]={ {43,{{71000040,true}}},{40,{}} };
constexpr MerchantDialogueRule kUnpaid[]={
    {45,{{71000038,true},{71000039,true}}},{44,{{71000038,true}}},{39,{}}
};
constexpr MerchantDialogueEnd kEndings[]={
    {27,false,{{71000030,true},{11026103,true}}},
    {14,false,{{71000031,true},{11026103,true}}},
    {52,false,{{71000033,true}}},
    {40,true,{{71000040,true}}},{43,true,{{71000040,false}}},
    {39,true,{{71000038,true},{71000039,false}}},
    {44,true,{{71000038,true},{71000039,true}}},
    {45,true,{{71000038,false},{71000039,false}}}
};
constexpr MerchantTextAsset kTextAssets[]={{0,"merchant.odlg"}};
constexpr MerchantProfile kProfile={world_maps::Firelink,6240,1411,1412,"Undead Female Merchant",
    firelink_encounter::kShop,unsigned(sizeof(firelink_encounter::kShop)/sizeof(firelink_encounter::kShop[0])),
    nullptr,kGreeting,kTalk,kPaid,kUnpaid,2,1,2,3,kEndings,8,kTextAssets,1,&talk_geometry_source::kFemale};
}
