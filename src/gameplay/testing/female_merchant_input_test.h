#pragma once
#include "gameplay/progression/female_merchant.h"
#include "firelink_input_test.h"
namespace ds::gameplay {
// Isolated initial placement/save is supplied by the fixture. During execution
// only ordinary A/B/SELECT edges are emitted; no reward or state APIs are called.
class FemaleMerchantInputTest {
public:
    struct View { bool grounded=false,alive=false; FemaleMerchant::Stage stage=FemaleMerchant::Stage::Closed; uint32_t items=0,souls=0; };
    struct Input { bool a=false,b=false,select=false,exit=false; };
    static bool fixture(int mode,const char* data,const char* save) {return mode==5 && FirelinkInputTest::isolated(data,save);}
    bool passed()const{return done_;}
    float elapsed()const{return elapsed_;}
    Input tick(float dt,const View& v) {
        Input out;if(!std::isfinite(dt)||dt<=0)return out;
        elapsed_+=dt;tap_-=dt;
        if(!started_){items_=v.items;souls_=v.souls;started_=true;}
        if(!v.alive || elapsed_>30){out.exit=true;return out;}
        if(elapsed_<1 || !v.grounded)return out;
        if(!select_sent_){select_sent_=true;out.select=true;return out;}
        if(v.items==items_+1 && v.souls+300==souls_) {
            if(bought_at_<0)bought_at_=elapsed_;
            if(elapsed_-bought_at_<4)return out;
            if(v.stage==FemaleMerchant::Stage::Closed){done_=true;out.exit=elapsed_-bought_at_>6;return out;}
            if(tap_<=0){out.b=true;tap_=.7f;}
        } else if(tap_<=0){out.a=true;tap_=.7f;}
        return out;
    }
private:
    bool started_=false,select_sent_=false,done_=false;
    float elapsed_=0,tap_=0,bought_at_=-1;
    uint32_t items_=0,souls_=0;
};
}
