#pragma once
namespace ds::gameplay {
// Test input only: a tap spans two HID polls. A physical hold takes ownership.
class ButtonTap {
public:
    struct Edges { bool down=false, held=false, up=false; };
    Edges tick(bool request, bool physical_hold=false) {
        if(physical_hold){release_=false;return {};}
        if(release_){release_=false;return {false,false,true};}
        if(request){release_=true;return {true,true,false};}
        return {};
    }
private:
    bool release_=false;
};
}
