#include "title_screen.h"
#include <cstdio>
#include <cstring>
#include <cmath>
#include <initializer_list>
namespace ds::ui {
namespace {
constexpr uint32_t white=rgba(240,240,240),gray=rgba(95,95,95),muted=rgba(180,180,180);
// English FMG Menu_others[130001/130005], System_message_win32[9]. CREDITS is an adaptation.
const char* const labels[]={"NEW GAME","CONTINUE","OPTIONS","CREDITS"};
int find(const UiSkin& skin,const char* name){
    for(uint32_t i=0;i<skin.spriteCount();++i)if(!std::strcmp(skin.spriteAt(i)->name,name))return int(i);
    return -1;
}
}
TitleScreen::TitleScreen(){
    upper_.attach({upper_cmds_,384,upper_text_,sizeof(upper_text_),upper_hits_,1});
    lower_.attach({lower_cmds_,96,lower_text_,sizeof(lower_text_),lower_hits_,16});
}
bool TitleScreen::initialize(const UiSkin& skin,bool can_continue,bool existing_save,TitleOptions options,const char* refusal){
    skin_=nullptr;
    if(!skin.valid())return false;
    logo_=find(skin,"title.logo");cursor_=find(skin,"title.cursor");
    if(logo_<0||cursor_<0)return false;
    skin_=&skin;can_continue_=can_continue;existing_save_=existing_save;options_=options;refusal_=refusal;
    uint32_t bits;std::memcpy(&bits,&options_.ambience_gain,sizeof(bits));
    if((bits&0x7f800000u)==0x7f800000u||options_.ambience_gain<=0)options_.ambience_gain=1;
    if(options_.ambience_gain>1.5f)options_.ambience_gain=1.5f;
    if(options_.ambience_gain<0.25f)options_.ambience_gain=0.25f;
    selection_=can_continue?1:0;page_=TitlePage::Main;rebuild();return true;
}
TitleAction TitleScreen::update(const TitleInput& in){
    if(!skin_)return TitleAction::Error;
    if(page_==TitlePage::Controls){
        if(in.back){page_=TitlePage::Options;selection_=2;rebuild();return TitleAction::None;}
        if(in.left)viewed_=app::DeviceMode((unsigned(viewed_)+2)%3);
        if(in.right)viewed_=app::DeviceMode((unsigned(viewed_)+1)%3);
        if(in.tab_left)controls_page_=(controls_page_+2)%3;
        if(in.tab_right||in.accept)controls_page_=(controls_page_+1)%3;
        if(in.up)selection_=(selection_+5)%6;
        if(in.down)selection_=(selection_+1)%6;
        if(in.touch)if(const auto* h=lower_.hitTest(in.touch_x,in.touch_y)){
            if(h->kind==HitKind::Tab)viewed_=app::DeviceMode(h->index);
            else if(h->kind==HitKind::ListRow)selection_=h->index;
            else if(h->index==0)viewed_=device_.mode;
            else if(h->index==1)controls_page_=(controls_page_+1)%3;
            else {page_=TitlePage::Options;selection_=2;}
        }
        rebuild();return TitleAction::None;
    }
    bool accept=in.accept;
    const int count=page_==TitlePage::Main?4:page_==TitlePage::ConfirmNewGame?2:page_==TitlePage::Options?4:1;
    if(in.back){page_=TitlePage::Main;selection_=0;rebuild();return TitleAction::None;}
    if(in.up)selection_=(selection_+count-1)%count;
    if(in.down)selection_=(selection_+1)%count;
    if(in.touch){
        if(const HitRegion* h=lower_.hitTest(in.touch_x,in.touch_y)){
            selection_=h->index;accept=true;
        }
    }
    if(page_==TitlePage::Main&&accept){
        switch(selection_){
        case 0:if(existing_save_){page_=TitlePage::ConfirmNewGame;selection_=0;}else return TitleAction::NewGame;break;
        case 1:if(can_continue_)return TitleAction::Continue;break;
        case 2:page_=TitlePage::Options;selection_=0;break;
        case 3:page_=TitlePage::Credits;selection_=0;break;
        }
    }else if(page_==TitlePage::ConfirmNewGame&&accept){
        if(selection_==1)return TitleAction::NewGame;
        page_=TitlePage::Main;selection_=0;
    }else if(page_==TitlePage::Options&&(accept||in.left||in.right)){
        if(selection_==0)options_.sound=!options_.sound;
        else if(selection_==1){
            const float step=in.left?-0.25f:0.25f;
            options_.ambience_gain+=step;
            if(options_.ambience_gain>1.5f)options_.ambience_gain=0.25f;
            if(options_.ambience_gain<0.25f)options_.ambience_gain=1.5f;
        }else if(accept && selection_==2){page_=TitlePage::Controls;selection_=0;viewed_=device_.mode;controls_page_=0;}
        else if(accept){page_=TitlePage::Main;selection_=2;}
    }else if(page_==TitlePage::Credits&&accept){page_=TitlePage::Main;selection_=3;}
    rebuild();return TitleAction::None;
}
void TitleScreen::line(int y,const char* text,uint32_t color,bool small){
    lower_.skinTextCentered(*skin_,small?SkinFont::Small:SkinFont::Body,8,304,y,text,color);
}
void TitleScreen::rebuild(){
    upper_.clear();lower_.clear();
    upper_.rect(0,0,400,240,rgba(0,0,0));lower_.rect(0,0,320,240,rgba(0,0,0));
    if(page_==TitlePage::Controls){controls();return;}
    upper_.sprite(16,78,368,48,logo_,rgba(255,255,255));
    upper_.skinTextCentered(*skin_,SkinFont::Body,0,400,140,"D E M A K E",muted);
    int first=62,spacing=32,count=4;
    if(page_==TitlePage::Main){
        lower_.sprite(30,first+selection_*spacing-5,260,28,cursor_,skin_->spriteAt(uint32_t(cursor_))->tint);
        for(int i=0;i<4;++i)line(first+i*spacing,labels[i],i==1&&!can_continue_?gray:white);
        if(!can_continue_&&refusal_)line(196,refusal_,muted,true);
        line(218,"A: Confirm    B: Back",muted,true);
    }else if(page_==TitlePage::ConfirmNewGame){
        line(32,"START A NEW GAME?",white);
        line(64,"Existing save will be archived.",muted,true);
        line(82,"Your old files will be preserved.",muted,true);
        first=122;spacing=32;count=2;
        lower_.sprite(30,first+selection_*spacing-5,260,28,cursor_,skin_->spriteAt(uint32_t(cursor_))->tint);
        line(first,"CANCEL",white);line(first+spacing,"NEW GAME",white);
    }else if(page_==TitlePage::Options){
        line(24,"OPTIONS",white);first=62;spacing=34;count=4;
        lower_.sprite(30,first+selection_*spacing-5,260,28,cursor_,skin_->spriteAt(uint32_t(cursor_))->tint);
        line(first,options_.sound?"SOUND: ON":"SOUND: OFF",white);
        char text[48];std::snprintf(text,sizeof(text),"AMBIENCE: %u%%",unsigned(options_.ambience_gain*100+0.5f));
        line(first+spacing,text,white);line(first+2*spacing,"CONTROLS",white);line(first+3*spacing,"BACK",white);
        line(196,"Applies to this session",muted,true);
        line(218,"Left/Right: Change    B: Back",muted,true);
    }else{
        line(24,"CREDITS",white);
        line(64,"DARK SOULS REMASTERED",white);
        line(92,"Original game: FromSoftware",muted,true);
        line(112,"Published by Bandai Namco",muted,true);
        line(145,"DarkSouls3DS / DEMAKE",white);
        line(169,"Independent Nintendo 3DS adaptation",muted,true);
        first=208;count=1;line(first,"BACK",white);
    }
    for(int i=0;i<count;++i)lower_.hit(20,first+i*spacing-6,280,30,HitKind::Command,uint16_t(i));
}
} // namespace ds::ui

namespace ds::ui {
void TitleScreen::controls(){
    constexpr uint32_t gold=rgba(204,171,111),dim=rgba(94,84,68);
    const bool analog=viewed_!=app::DeviceMode::Old,cpp=viewed_==app::DeviceMode::Cpp;
    const bool remastered=viewed_==app::DeviceMode::New; // what Controls: Auto gives there
    const char* rows[3][6]={
        {"Circle Pad: move",analog?"Right stick: look / aim / target":"D-pad L/R: camera / target", remastered?"X: lock / release / recenter":"Up: lock / release / recenter",
         "A tap: roll / backstep","A hold: sprint; tap again: jump","A on ladder: slide"},
        {"R: light attack / bow draw",remastered?"ZR: heavy / select bow ammo":analog?"ZR or Y: heavy; Y: bow ammo":"Y: heavy / select bow ammo",
         analog?"L: guard / bow aim; ZL: parry":"L: guard / bow aim; L+Y: parry",
         remastered?"R+ZR or touch: change grip":"R+Y or touch: change grip",remastered?"B+R: kick; B+ZR: jump attack":"B+R: kick; B+Y: jump attack",
         remastered?"Y: use; D-pad: item, spell, hands":"X: next item; Down: use item"},
        {"B: interact","Menus: A confirm, B back", "Touch: Inventory / Equipment",
         "Menu: D-pad; L/R: tabs","START: pause; SELECT+START: exit",remastered?"System > Controls: other layout":analog?"L+Y also parries":"Old 3DS: no second stick"}
    };
    upper_.skinTextCentered(*skin_,SkinFont::Body,0,400,8,"CONTROLS",gold);
    upper_.skinTextCentered(*skin_,SkinFont::Small,0,400,29,app::deviceModeName(viewed_),white);
    // Port-authored front-view schematic. Rounded silhouettes are bounded bands
    // in the existing draw list: no atlas, new renderer primitive or live asset.
    // Physical proportions are schematic; the top/bottom LCD aspects are 5:3/4:3.
    constexpr uint32_t edge=rgba(127,126,120),shell=rgba(40,42,43),lid=rgba(23,25,26);
    constexpr uint32_t well=rgba(9,11,12),screen=rgba(17,22,25),keyface=rgba(55,57,56);
    const int dx=cpp?-17:0;
    auto rounded=[&](int x,int y,int w,int h,int r,uint32_t color){
        // Coalesce equal-width scanlines; at most 2*r+1 rectangles.
        int previous=-1,start=0;
        for(int row=0;row<=r;++row){
            const int d=r-row;
            const int inset=row==r?0:r-int(std::sqrt(float(r*r-d*d)));
            if(inset!=previous){
                if(previous>=0){upper_.rect(x+previous,y+start,w-2*previous,row-start,color);
                    upper_.rect(x+previous,y+h-row,w-2*previous,row-start,color);}
                previous=inset;start=row;
            }
        }
        upper_.rect(x,y+start,w,h-2*start,color);
    };
    auto disk=[&](int x,int y,int radius,uint32_t color){rounded(x-radius,y-radius,radius*2+1,radius*2+1,radius,color);};
    auto text=[&](int x,int y,int w,const char* s,uint32_t color){upper_.skinTextCentered(*skin_,SkinFont::Small,x,w,y,s,color);};
    const bool movement=controls_page_==0,combat=controls_page_==1,menus=controls_page_==2;
    const bool left=movement&&selection_==0,look=movement&&selection_==1;
    const bool dpad=(movement&&((!remastered&&selection_==2)||(!analog&&selection_==1)))||(combat&&selection_==5)||(menus&&selection_==3);
    const bool rkey=combat&&(selection_==0||selection_==3||selection_==4);
    const bool lkey=combat&&selection_==2;
    // Rows 3-5 of movement are the roll/run button (A); B interacts in the world; menus keep A/B.
    const bool zl=analog&&combat&&selection_==2,zr=analog&&combat&&(selection_==1||(remastered&&(selection_==3||selection_==4)));
    if(cpp){
        // CPP cradle extends to the right of the original console; only it gets
        // the large right Circle Pad. ZL/ZR sit on the rear shoulder line.
        rounded(57,125,301,91,16,edge);rounded(58,126,299,89,15,lid);
    }
    rounded(91+dx,44,218,80,9,edge);rounded(92+dx,45,216,78,8,lid);
    // Wide upper LCD, centered camera aperture, two speaker grilles.
    rounded(142+dx,49,116,71,3,rgba(65,66,65));upper_.rect(144+dx,51,112,67,screen);
    upper_.rect(144+dx,51,112,1,rgba(38,44,47));
    disk(200+dx,47,1,edge);
    for(int side:{116,281})for(int row=0;row<3;++row)for(int col=0;col<2;++col)
        upper_.rect(side+dx+col*4,79+row*4,2,2,rgba(70,72,70));
    rounded(94+dx,124,212,6,3,rgba(89,90,87));upper_.rect(105+dx,127,190,2,lid);
    rounded(88+dx,131,224,85,10,edge);rounded(89+dx,132,222,83,9,shell);
    const bool touch=menus&&selection_==2;
    rounded(158+dx,135,84,64,3,touch?gold:well);upper_.rect(160+dx,137,80,60,screen);
    upper_.rect(160+dx,137,80,1,rgba(42,47,49));
    disk(121+dx,153,15,left?gold:well);disk(121+dx,152,12,edge);disk(121+dx,153,10,keyface);
    // A raised cross, not four separate buttons.
    upper_.rect(109+dx,182,25,9,dpad?gold:edge);upper_.rect(117+dx,174,9,25,dpad?gold:edge);
    upper_.rect(110+dx,183,23,7,keyface);upper_.rect(118+dx,175,7,23,keyface);
    upper_.rect(119+dx,184,5,5,well);
    auto button=[&](int x,int y,const char* s,bool active){
        if(viewed_==app::DeviceMode::New)y-=9;
        disk(x+dx,y,8,active?gold:edge);disk(x+dx,y,7,active?rgba(110,86,45):lid);
        text(x+dx-8,y-6,17,s,active?gold:white);
    };
    button(280,160,"X",remastered?movement&&selection_==2:combat&&selection_==5);
    button(266,175,"Y",remastered?combat&&selection_==5:combat&&selection_>=1&&selection_<=4);
    button(294,175,"A",(movement&&selection_>=3)||(menus&&selection_==1));
    button(280,190,"B",(menus&&selection_<=1)||(combat&&selection_==4));
    if(analog){
        if(cpp){disk(329,153,17,look?gold:well);disk(329,152,14,edge);disk(329,153,12,keyface);}
        else {disk(261,144,7,look?gold:edge);disk(261,144,5,keyface);}
        text(cpp?38:123,111,25,"ZL",zl?gold:muted);
        text(cpp?340:253,111,25,"ZR",zr?gold:muted);
    }
    // Shoulder callouts lie outside the lid, while the actual button locations
    // are indicated along the hinge. No labels are placed over the LCDs.
    upper_.rect(72+dx,128,20,1,lkey?gold:dim);text(58+dx,121,14,"L",lkey?gold:white);
    upper_.rect(308+dx,128,15,1,rkey?gold:dim);text(323+dx,121,14,"R",rkey?gold:white);
    const bool system=menus&&selection_==4;
    text(175+dx,201,50,"HOME",muted);
    if(viewed_==app::DeviceMode::New){
        text(249,190,62,"START",system?gold:muted);text(249,202,62,"SELECT",system?gold:muted);
    }else{
        text(92+dx,201,62,"SELECT",system?gold:muted);text(249+dx,201,53,"START",system?gold:muted);
    }
    upper_.skinTextCentered(*skin_,SkinFont::Small,0,400,223,rows[controls_page_][selection_],gold);
    // Touch regions never overlap rows or the footer; 320x240 native layout.
    const char* tabs[]={"OLD","NEW","CPP"};
    for(int i=0;i<3;++i){
        const int x=5+i*104;
        lower_.frame(x,5,102,25,unsigned(viewed_)==unsigned(i)?gold:dim);
        lower_.skinTextCentered(*skin_,SkinFont::Small,x,102,11,tabs[i],white);
        lower_.hit(x,5,102,25,HitKind::Tab,uint16_t(i));
    }
    char status[96];std::snprintf(status,sizeof(status),"Active: %s",device_.model_known?app::deviceModeName(device_.mode):"Unknown (base controls)");
    line(36,status,gold,true);
    const char* state=device_.new_model?(device_.cstick_fresh?"C-Stick: fresh input":device_.cstick_service?"C-Stick: waiting for input":"C-Stick unavailable; D-pad works"):app::cppStatusName(device_.cpp);
    if(!device_.new_model && device_.cpp==app::CppStatus::Searching)state="CPP searching: ZL / ZR to wake";
    if(!device_.new_model && device_.cpp==app::CppStatus::Lost)state="CPP lost: ZL / ZR to reconnect";
    line(52,state,muted,true);
    const char* page[]={"1/3  MOVEMENT / CAMERA","2/3  COMBAT / ITEMS","3/3  MENUS / CONTEXT"};
    line(72,page[controls_page_],white,true);
    lower_.sprite(7,92+selection_*17,306,18,cursor_,skin_->spriteAt(uint32_t(cursor_))->tint);
    for(unsigned i=0;i<6;++i){
        line(94+int(i)*17,rows[controls_page_][i],i==unsigned(selection_)?gold:white,true);
        lower_.hit(7,91+int(i)*17,306,17,HitKind::ListRow,uint16_t(i));
    }
    const char* foot[]={"ACTIVE","A: PAGE","B: BACK"};
    if(movement)line(189,remastered?"Locked: tilt then center the C-Stick":analog?"Locked: D-pad L/R; tilt then center":"Locked: press D-pad Left / Right",muted,true);
    for(int i=0;i<3;++i){lower_.frame(5+i*104,202,102,24,dim);lower_.skinTextCentered(*skin_,SkinFont::Small,5+i*104,102,208,foot[i],white);lower_.hit(5+i*104,202,102,24,HitKind::Command,uint16_t(i));}
    line(229,"Left/Right: device   L/R: page",muted,true);
}
} // namespace ds::ui
