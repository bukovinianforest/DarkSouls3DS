#pragma once
#include "merchant.h"
#include "female_merchant_profile.h"

namespace ds::gameplay {
// Source-compatible facade for existing Firelink callers and saved stock.
class FemaleMerchant:public Merchant {
public:
    FemaleMerchant():Merchant(female_merchant_profile::kProfile){}
    static constexpr unsigned kItems=sizeof(firelink_encounter::kShop)/sizeof(firelink_encounter::kShop[0]);
    bool choose(unsigned slot){return chooseUnconditional(slot);}
    static bool available(const ProgressionState& p){return Merchant(female_merchant_profile::kProfile).available(p);}
    static constexpr uint32_t stockLedger(unsigned row,unsigned sold){return MerchantTransaction::stockLedger(row,sold);}
    static unsigned remaining(unsigned index,const ProgressionState& p){return Merchant(female_merchant_profile::kProfile).remaining(index,p);}
    static Purchase buy(unsigned index,ProgressionState& p,unsigned amount=1){return Merchant(female_merchant_profile::kProfile).buy(index,p,amount);}
};
}
