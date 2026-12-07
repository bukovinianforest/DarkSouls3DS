#include "character_creator.h"
#include <cstdio>
#include <cstring>
#include <initializer_list>
namespace ds::ui {
namespace {
constexpr auto gold=rgba(214,185,115),white=rgba(232,231,223),dim=rgba(177,171,156);
constexpr const char* tabs[]={"Name","Class","Look","Gift","Ready"};
constexpr const char* letters="ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-' ";
}
CharacterCreator::CharacterCreator() {
    upper_.attach({top_cmds_,24,top_text_,sizeof(top_text_),top_hits_,1});
    lower_.attach({bottom_cmds_,192,bottom_text_,sizeof(bottom_text_),bottom_hits_,64});rebuild();
}
bool CharacterCreator::setSkin(const UiSkin& skin) {
    if(!skin.valid() || !skin.glyph(SkinFont::Body,'A') || !skin.glyph(SkinFont::Small,'A'))return false;
    for(auto id:{SkinSprite::MenuBackdrop,SkinSprite::MenuTitleLine,SkinSprite::MenuCursorRow,
                 SkinSprite::MenuListLine,SkinSprite::MenuPopupBg})
        if(skin.spriteIndex(id)<0)return false;
    skin_=&skin;rebuild();return true;
}
unsigned CharacterCreator::rows() const {return page_==3?4:page_==1?gameplay::creation_source::kProfileCount:page_==2?2:1;}
void CharacterCreator::page(unsigned p) {face_menu_=false;page_=p;selection_=0;closeup_=p==2;error_[0]=0;}
void CharacterCreator::rotate(float d) {yaw_+=d;if(yaw_>6.283185f)yaw_-=6.283185f;if(yaw_<0)yaw_+=6.283185f;}
void CharacterCreator::error(const char* s){std::snprintf(error_,sizeof(error_),"%s",s?s:"");rebuild();}
CreationResult CharacterCreator::activate(int c) {
    error_[0]=0;
    if(c>=100&&c<105){page(unsigned(c-100));return CreationResult::Editing;}
    if(c==200){if(page_)page(page_-1);else return CreationResult::Cancel;}
    if(c==201){if(page_<4)page(page_+1);else if(gameplay::creationDraftValid(draft_))return CreationResult::Confirm;}
    if(c==210)rotate(-.3f);
    if(c==211)closeup_=!closeup_;
    if(c==212)helmet_=!helmet_;
    if(c==213)rotate(.3f);
    if(c==0&&page_==0){keyboard_=true;key_=0;}
    if(page_==1&&c>=0&&c<int(gameplay::creation_source::kProfileCount)){draft_.source_class=gameplay::creation_source::kProfiles[c].id;closeup_=false;}
    if(page_==2&&c==0){face_menu_=true;previous_face_=draft_.face;closeup_=true;helmet_=false;}
    if(page_==2&&c==1){draft_.hair^=1;closeup_=true;helmet_=false;}
    if(page_==3&&c>=0&&c<4){gift_=unsigned(c);draft_.gift_row=gameplay::kCreationGifts[gift_].row;}
    return CreationResult::Editing;
}
CreationResult CharacterCreator::update(const TitleInput& in) {
    if(face_menu_) {
        const unsigned count=gameplay::appearance_source::kFaceCount;
        unsigned index=unsigned(draft_.face-1000);
        if(in.up)index=(index+count-1)%count;
        if(in.down)index=(index+1)%count;
        if(in.left)index=(index+count-5)%count;
        if(in.right)index=(index+5)%count;
        draft_.face=gameplay::appearance_source::kFaces[index].id;
        if(in.accept)face_menu_=false;
        if(in.back){draft_.face=previous_face_;face_menu_=false;}
        if(in.touch)if(const auto* h=lower_.hitTest(in.touch_x,in.touch_y)) {
            if(h->index>=300 && h->index<300+count)draft_.face=gameplay::appearance_source::kFaces[h->index-300].id;
            else if(h->index==401)face_menu_=false;
            else if(h->index==402){draft_.face=previous_face_;face_menu_=false;}
            else if(h->index==400)draft_.face=gameplay::appearance_source::kFaces[(index+5)%count].id;
        }
        rebuild();return CreationResult::Editing;
    }
    if(keyboard_) {
        if(in.left)key_=(key_+42)%43;
        if(in.right)key_=(key_+1)%43;
        if(in.up)key_=(key_+33)%43;
        if(in.down)key_=(key_+10)%43;
        int k=in.accept?int(key_):-1;
        if(in.touch)if(const auto* h=lower_.hitTest(in.touch_x,in.touch_y))k=h->index;
        if(in.back)k=42;
        if(k>=0&&k<39){size_t n=std::strlen(draft_.name);if(n<16){char c=letters[k];if(!upper_case_&&c>='A'&&c<='Z')c+=32;draft_.name[n]=c;draft_.name[n+1]=0;}}
        if(k==39){size_t n=std::strlen(draft_.name);if(n)draft_.name[n-1]=0;}
        if(k==40)draft_.name[0]=0;
        if(k==41)upper_case_=!upper_case_;
        if(k==42){if(!gameplay::creationNameValid(draft_.name))std::strcpy(draft_.name,"Chosen Undead");keyboard_=false;}
        rebuild();return CreationResult::Editing;
    }
    // Focus is shared by D-pad and touch. Bottom actions remain reachable on every page.
    const unsigned row_count=rows(), count=row_count+6;
    if(in.up)selection_=(selection_+count-1)%count;
    if(in.down)selection_=(selection_+1)%count;
    int command=-1;
    if(in.left||in.right){
        if(page_==1&&selection_<row_count){
            unsigned selected=0;for(unsigned i=0;i<row_count;++i)if(gameplay::creation_source::kProfiles[i].id==draft_.source_class)selected=i;
            command=int((selected+row_count+(in.right?1:-1))%row_count);
        }
        else if(page_==2&&selection_<row_count)command=int(selection_);
        else if(selection_<row_count&&page_==3)command=int((gift_+(in.right?1:3))%4);
        else rotate(in.right?.2f:-.2f);
    }
    if(in.accept)command=selection_<row_count?int(selection_):selection_<row_count+4?210+int(selection_-row_count):200+int(selection_-row_count-4);
    if(in.back)command=200;
    if(in.touch)if(const auto* h=lower_.hitTest(in.touch_x,in.touch_y))command=h->index;
    const auto result=command>=0?activate(command):CreationResult::Editing;rebuild();return result;
}
void CharacterCreator::rebuild() {
    upper_.clear();lower_.clear();
    const auto& profile=*gameplay::creation_source::profile(draft_.source_class);
    const char* loadout=profile.id==3000?"Longsword / Heater Shield":profile.id==3002?"Scimitar / Leather Shield":
        profile.id==3003?"Bandit's Knife / Target Shield":"Broadsword / Tower Kite Shield";
    char stats1[64],stats2[64];
    std::snprintf(stats1,sizeof(stats1),"VIT %2u  ATT %2u  END %2u  STR %2u",profile.stats[0],profile.stats[1],profile.stats[2],profile.stats[3]);
    std::snprintf(stats2,sizeof(stats2),"DEX %2u  RES %2u  INT %2u  FTH %2u",profile.stats[4],profile.stats[5],profile.stats[6],profile.stats[7]);
    // The source parchment, ink cursor, separators and DSFont24 glyphs are reused
    // from ui_original.dsu. Only placements and touch areas adapt to 320x240.
    auto sprite=[&](UiDrawList& out,SkinSprite id,int x,int y,int w,int h) {
        if(skin_) {const auto* r=skin_->sprite(id);if(r)out.sprite(x,y,w,h,skin_->spriteIndex(id),r->tint);}
    };
    auto text=[&](int x,int y,const char* value,uint32_t colour,int width=300) {
        if(skin_)lower_.skinText(*skin_,SkinFont::Small,x,y,value,colour,width);
    };
    upper_.rect(0,0,400,31,rgba(0,0,0,160));
    if(skin_) {
        upper_.skinText(*skin_,SkinFont::Body,14,8,draft_.name,white,240);
        upper_.skinTextRight(*skin_,SkinFont::Body,386,8,profile.name,white);
        upper_.skinText(*skin_,SkinFont::Small,14,221,closeup_?"Portrait":"Full figure",dim);
        upper_.skinTextRight(*skin_,SkinFont::Small,386,221,"L / R: rotate",dim);
    }
    sprite(upper_,SkinSprite::MenuTitleLine,12,29,376,3);
    lower_.rect(0,0,320,240,rgba(0,0,0));
    sprite(lower_,SkinSprite::MenuBackdrop,0,0,320,240);
    auto button=[&](int x,int y,int w,int h,const char* value,int id,bool selected) {
        if(selected)sprite(lower_,SkinSprite::MenuCursorRow,x,y,w,h);
        else sprite(lower_,SkinSprite::MenuListLine,x+2,y+h-3,w-4,3);
        if(skin_)lower_.skinTextCentered(*skin_,SkinFont::Body,x+4,w-8,y+(h-skin_->lineHeight(SkinFont::Body))/2,value,white);
        lower_.hit(x,y,w,h,HitKind::Command,uint16_t(id));
    };
    if(face_menu_) {
        text(10,8,"FACE  /  PEOPLE OF LORDRAN",gold);
        const unsigned index=unsigned(draft_.face-1000),first=(index/5)*5;
        for(unsigned i=first;i<first+5;++i)button(8,32+int(i-first)*29,304,27,gameplay::appearance_source::kFaces[i].name,300+int(i),i==index);
        text(10,184,"Up/down: preview   A: select",dim);
        button(8,206,98,30,"Back",402,false);button(110,206,98,30,first?"1 - 5":"6 - 10",400,false);button(212,206,100,30,"Select",401,true);
        return;
    }
    if(keyboard_) {
        text(8,8,"NAME  /  16 ASCII CHARACTERS",gold);
        text(8,27,draft_.name,white,304);sprite(lower_,SkinSprite::MenuTitleLine,4,42,312,3);
        for(int i=0;i<39;++i){char c=letters[i];if(!upper_case_&&c>='A'&&c<='Z')c+=32;char s[]={c,0};button(5+(i%10)*31,50+(i/10)*28,29,26,c==' '?"_":s,i,key_==unsigned(i));}
        button(5,166,74,30,"Delete",39,key_==39);button(83,166,74,30,"Clear",40,key_==40);
        button(161,166,74,30,"Aa",41,key_==41);button(239,166,76,30,"Done",42,key_==42);
        text(8,211,"D-pad: select   A: type   B: done",dim);return;
    }
    for(unsigned i=0;i<5;++i)button(int(i)*64,0,63,28,tabs[i],100+int(i),page_==i);
    if(page_==0){
        text(10,43,"YOUR NAME",gold);button(8,61,304,34,draft_.name,0,selection_==0);
        text(10,109,"Tap to open the keyboard.",dim);text(10,126,"Letters, numbers, space, - and '",dim);
        text(10,145,"Empty name: Chosen Undead",dim);
    } else if(page_==1) {
        for(unsigned i=0;i<gameplay::creation_source::kProfileCount;++i){
            const auto& p=gameplay::creation_source::kProfiles[i];char label[40];
            std::snprintf(label,sizeof(label),"%s%s / %u",p.id==profile.id?"* ":"",p.name,p.level);
            button(8+int(i%2)*156,34+int(i/2)*31,148,29,label,int(i),selection_==i);
        }
        text(10,104,stats1,white);text(10,120,stats2,white);
        text(10,138,loadout,dim);text(10,153,profile.extra_good?"Starts with the Master Key.":"Class sets starting equipment and stats.",dim);
    } else if(page_==2) {
        char face[64];std::snprintf(face,sizeof(face),"Face: %s",gameplay::appearance_source::face(draft_.face)->name);
        button(8,37,304,30,face,0,selection_==0);
        button(8,72,304,30,draft_.hair?"Hair: Style II":"Hair: Style I",1,selection_==1);
        text(10,115,"Male / average physique",white);
        text(10,134,"Face type does not change your class.",dim);
        text(10,151,"Human preview; start as Hollow.",dim);
    } else if(page_==3) {
        for(unsigned i=0;i<4;++i){char text[40];std::snprintf(text,sizeof(text),"%c %s",gift_==i?'*':' ',gameplay::kCreationGifts[i].name);button(8,34+int(i)*28,304,26,text,int(i),selection_==i);}
        text(10,151,gameplay::kCreationGifts[gift_].effect,dim,300);
    } else {
        char title[40];std::snprintf(title,sizeof(title),"%s / Level %u",profile.name,profile.level);
        button(8,36,304,28,title,0,selection_==0);
        text(10,72,draft_.name,gold);text(10,89,gameplay::appearance_source::face(draft_.face)->name,white);
        text(10,106,gameplay::kCreationGifts[gift_].name,white);
        text(10,124,loadout,dim);text(10,146,"Old progress archived on Begin.",gold);
    }
    const unsigned row_count=rows();
    button(8,170,58,28,"<",210,selection_==row_count);button(70,170,87,28,closeup_?"Full":"Face",211,selection_==row_count+1);
    button(161,170,87,28,helmet_?"Helm off":"Helm on",212,selection_==row_count+2);button(252,170,60,28,">",213,selection_==row_count+3);
    button(8,205,146,31,page_?"Back":"Cancel",200,selection_==row_count+4);button(166,205,146,31,page_==4?"Begin":"Next",201,selection_==row_count+5);
    if(error_[0]){sprite(lower_,SkinSprite::MenuPopupBg,4,70,312,85);const char* starts[5];int lengths[5];bool trunc=false;
        int n=wrapText(error_,36,5,starts,lengths,&trunc);for(int i=0;i<n;++i)if(skin_)lower_.skinTextSpan(*skin_,SkinFont::Small,12,77+i*13,starts[i],lengths[i],rgba(255,151,126),trunc&&i==n-1);}
}
}
