#pragma once
#include "merchant_profile.h"
#include "oscar_dialogue.h"
#include <cstdio>
#include <cstring>

namespace ds::gameplay {
// Reuse one64-record ODLG view. File IO occurs only on accepted UI state
// changes, never in the frame update; text remains independent of DSP.
class MerchantText {
public:
    bool select(const MerchantProfile& profile,const char* directory,uint16_t state) {
        if(!profile.text_assets || !profile.text_asset_count){clear();return false;}
        const char* file=nullptr;
        for(unsigned i=0;i<profile.text_asset_count;++i) {
            const auto& asset=profile.text_assets[i];
            if(!asset.state && !file)file=asset.file;
            if(asset.state==state){file=asset.file;break;}
        }
        if(!directory || !file){clear();return false;}
        char path[sizeof(path_)];
        const int n=std::snprintf(path,sizeof(path),"%s/%s",directory,file);
        if(n<0 || unsigned(n)>=sizeof(path)){clear();return false;}
        if(bank_.valid() && !std::strcmp(path_,path))return bank_.lineCount(state)!=0;
        clear();
        if(!bank_.loadFile(path))return false;
        std::strcpy(path_,path);
        return bank_.lineCount(state)!=0;
    }
    void clear(){bank_.clear();path_[0]=0;}
    const OscarDialogueLine* line(uint16_t state,uint16_t index)const{return bank_.line(state,index);}
    uint16_t lineCount(uint16_t state)const{return bank_.lineCount(state);}
private:
    OscarDialogueBank bank_{};
    char path_[256]{};
};
}
