#pragma once
#include "progression_state.h"

namespace ds::gameplay {
// Shared source-shop transaction. Row IDs are global ShopLineupParam identities;
// the existing port ledger encoding is retained for previously saved purchases.
struct MerchantTransaction {
    enum class Result : uint8_t { Bought, Invalid, NoSouls, SoldOut, Capacity };
    static constexpr unsigned kLedgerSlots = 8;     // ids of one row; a larger stock runs on into those of the next rows
    static constexpr int kMaxStock = 16;            // the most is 13 (row 6420); the rows after 4407 and 6420 are unlimited
    static constexpr uint32_t kLedgerBase = 0x6f000000u;
    static constexpr uint32_t stockLedger(unsigned row, unsigned sold) {
        return kLedgerBase + row*kLedgerSlots + sold;
    }
    template<class Row> static bool valid(const Row& item) {
        return item.category<=3 && item.quantity>=-1 && item.quantity<=kMaxStock &&
            item.row<=(UINT32_MAX-kLedgerBase-(kMaxStock-1))/kLedgerSlots;
    }
    template<class Row> static unsigned remaining(const Row& item,const ProgressionState& p) {
        if(!valid(item))return 0;
        if(item.flag && p.flag(item.flag))return 0;
        if(item.quantity<0)return UINT32_MAX;
        unsigned sold=0;
        for(unsigned i=0;i<unsigned(item.quantity);++i)sold+=p.flag(stockLedger(item.row,i));
        return unsigned(item.quantity)-sold;
    }
    // Availability belongs to the NPC profile and is re-evaluated by the caller
    // at confirm. max_owned is the supported source stack bound (not stock).
    template<class Row> static Result buy(const Row& item,ProgressionState& p,
                                         unsigned amount,unsigned max_owned) {
        if(!valid(item) || !amount || amount>99 || !max_owned)return Result::Invalid;
        const unsigned left=remaining(item,p);
        if(left<amount)return Result::SoldOut;
        const uint64_t total=uint64_t(item.price)*amount;
        if(total>p.souls())return Result::NoSouls;
        const auto key=inventoryKey(ItemKind(item.category),item.item);
        const unsigned owned=p.quantity(key);
        if(owned>=max_owned || amount>max_owned-owned)return Result::Capacity;
        ProgressionState next=p;
        auto snapshot=next.snapshot();snapshot.souls-=uint32_t(total);
        if(!next.restore(snapshot) || !next.add(key,amount))return Result::Capacity;
        if(item.quantity>=0) {
            unsigned recorded=0;
            for(unsigned i=0;i<unsigned(item.quantity) && recorded<amount;++i) {
                const auto key=stockLedger(item.row,i);
                if(next.flag(key))continue;
                if(!next.setFlag(key))return Result::Capacity;
                ++recorded;
            }
            if(recorded!=amount)return Result::Capacity;
            if(left==amount && item.flag && !next.setFlag(item.flag))return Result::Capacity;
        }
        p=next;return Result::Bought;
    }
};
}
