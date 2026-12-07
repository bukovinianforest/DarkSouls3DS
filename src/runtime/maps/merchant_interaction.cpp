#include "burg_module.h"
#include "runtime/game_runtime.h"
#include "gameplay/progression/talk_geometry.h"
namespace ds::runtime {
using namespace ds::app;
bool BurgSeamModule::merchantInRange(GameRuntime& rt,bool opening) {
    auto& map=session(rt);auto& merchant=map.merchant;const auto& profile=merchant.profile();
    auto& player=playerCharacter(rt);
    if(!map.merchant_ready || !profile.range || !merchant.available(persistentSession(rt).progression) ||
       !isFinite(player.health()) || player.health()<=0 || player.state()==CharacterState::Staggered ||
       (opening && !player.grounded()))return false;
    const auto& range=*profile.range;using Stage=Merchant::Stage;
    const float distance=opening?range.start:merchant.stage()==Stage::Talk?range.speech:
        merchant.stage()==Stage::Menu?range.menu:range.shop;
    for(int i=0;i<map.actors.actor_count;++i) {
        const auto& actor=map.actors.actors[i];if(uint32_t(actor.entity_id)!=profile.entity)continue;
        CharTransform transform;
        if(!actor.aliveForGameplay() || !isFinite(actor.health) || actor.health<=0 || !map.actors.world.visible(actor.ch) ||
           !map.actors.world.getTransform(actor.ch,&transform))return false;
        return TalkGeometry::sample(player.position(),transform.position,player.yaw()).within(
            distance,opening?range.start_metric:range.stop_metric);
    }
    return false;
}
bool BurgSeamModule::merchantInteraction(GameRuntime& rt,RuntimeFrame& f) {
    auto& map=session(rt);auto& merchant=map.merchant;auto& ui=dualScreen(rt);
    map.merchant_hint=!merchant.active() && !ui.menuOpen() && !ui.dialogueActive() && merchantInRange(rt,true);
    if(merchant.active()) {
        if(!merchantInRange(rt,false)){merchant.close();publishMerchant(rt);}
        return true;
    }
    if(map.merchant_hint && (f.down&KEY_A) && map.actors.door_hint<0 &&
       map.actors.ladder_hint<0 && map.actors.bonfire_hint<0) {
        if(merchant.open(persistentSession(rt).progression)){combatInput(rt).clear();publishMerchant(rt);}
        f.down&=~KEY_A;return true;
    }
    return false;
}
void BurgSeamModule::uiInput(GameRuntime& rt, RuntimeFrame& f) {
    auto& merchant=session(rt).merchant;
    if(merchant.active() && !merchantInRange(rt,false)){merchant.close();publishMerchant(rt);return;}
    if(merchant.stage()==Merchant::Stage::Shop) {
        const int page=(f.down&KEY_R?1:0)-(f.down&KEY_L?1:0);
        if(page){merchant.page(page);publishMerchant(rt);}
    }
}
void BurgSeamModule::publishMerchant(GameRuntime& rt) {
    auto& map=session(rt);
    auto& persistent=persistentSession(rt);
    auto& ui=dualScreen(rt);
    auto& merchant=map.merchant;using Stage=Merchant::Stage;
    if(merchant.active() && !merchantInRange(rt,false))merchant.close();
    if(!merchant.active()) {
        if(merchant.takeLineChange())persistent.finite_audio.stop();
        ui.clearDialogue();return;
    }
    const uint16_t text_state=merchant.stage()==Stage::Talk?merchant.state():1000;
    if(merchant.stage()!=Stage::Menu && !map.merchant_dialogue.select(merchant.profile(),map.map_dir,text_state)) {
        merchant.close();merchant.takeLineChange();persistent.finite_audio.stop();ui.clearDialogue();
        ui.postMessage("Merchant text unavailable",3,true);
        logf("Merchant missing ODLG entity=%lu state=%u",(unsigned long)merchant.profile().entity,text_state);return;
    }
    const bool line_changed=merchant.takeLineChange();
    if(line_changed && merchant.stage()!=Stage::Talk)persistent.finite_audio.stop();
    ds::ui::DialogueSnapshot d{};d.active=d.cancelable=true;
    d.vertical_choices=merchant.stage()!=Stage::Talk;
    std::snprintf(d.speaker,sizeof(d.speaker),"%s",merchant.profile().speaker);
    if(merchant.stage()==Stage::Talk) {
        const auto* line=map.merchant_dialogue.line(merchant.state(),merchant.line());
        if(!line){merchant.close();merchant.takeLineChange();persistent.finite_audio.stop();ui.clearDialogue();logf("Merchant missing ODLG state/line");return;}
        std::snprintf(d.text,sizeof(d.text),"%s",line->text);
        if(line_changed) {
            const bool requested=persistent.finite_audio.play(line->voice_id);
            logf("Merchant entity=%lu ESD=%u line=%u voice=%lu queued=%u ready=%u",(unsigned long)merchant.profile().entity,
                 merchant.state(),merchant.line(),(unsigned long)line->voice_id,unsigned(requested),unsigned(persistent.finite_audio.initialized()));
        }
    } else if(merchant.stage()==Stage::Menu) {
        d.choice_count=3;
        std::snprintf(d.text,sizeof(d.text),"Souls: %lu",(unsigned long)persistent.progression.souls());
        std::snprintf(d.choices[0],sizeof(d.choices[0]),"Purchase item");
        std::snprintf(d.choices[1],sizeof(d.choices[1]),"Talk");
        std::snprintf(d.choices[2],sizeof(d.choices[2]),"Leave");
    } else if(merchant.stage()==Stage::Shop) {
        std::snprintf(d.text,sizeof(d.text),"Souls: %lu\nL/R: page %u/%u    B: Back",(unsigned long)persistent.progression.souls(),merchant.page()+1,(merchant.itemCount()+2)/3);
        for(unsigned i=0;i<3 && merchant.page()*3+i<merchant.itemCount();++i) {
            const unsigned index=merchant.page()*3+i;
            const auto* name=map.merchant_dialogue.line(1000,uint16_t(index));
            const auto& item=*merchant.item(index);
            if(!name){merchant.close();ui.clearDialogue();return;}
            const unsigned stock=merchant.remaining(index,persistent.progression);
            if(stock==UINT32_MAX)std::snprintf(d.choices[i],sizeof(d.choices[i]),"%.20s %lu --",name->text,(unsigned long)item.price);
            else std::snprintf(d.choices[i],sizeof(d.choices[i]),"%.20s %lu x%u",name->text,(unsigned long)item.price,stock);
            ++d.choice_count;
        }
    } else {
        const auto index=merchant.selected();const auto& item=*merchant.item(index);
        const auto* name=map.merchant_dialogue.line(1000,uint16_t(index));
        if(!name){merchant.close();ui.clearDialogue();return;}
        const unsigned left=merchant.remaining(index,persistent.progression);
        char stock[32];if(left==UINT32_MAX)std::snprintf(stock,sizeof(stock),"Unlimited");else std::snprintf(stock,sizeof(stock),"%u",left);
        const ds::ui::ItemSpace spaces[]={ds::ui::ItemSpace::Weapon,ds::ui::ItemSpace::Armor,ds::ui::ItemSpace::Ring,ds::ui::ItemSpace::Goods};
        const char* limitation=item.category<4?ds::ui::alphaItemLimitation({spaces[item.category],item.item}):"Unsupported item category";
        const unsigned amount=merchant.amount();
        const uint64_t total=uint64_t(item.price)*amount;
        const auto souls=persistent.progression.souls();
        const unsigned owned=persistent.progression.quantity(inventoryKey(ItemKind(item.category),item.item));
        const auto maximum=merchant.maximumOwned(index);
        const char* unavailable=left<amount?"Sold out":total>souls?"Not enough souls":
            owned>=maximum || amount>maximum-owned?"Inventory full":nullptr;
        std::snprintf(d.text,sizeof(d.text),"%.48s\n%lu x%u  Stock: %s\nTotal %llu  Left %lu\n%s%s%s",
            name->text,(unsigned long)item.price,amount,stock,(unsigned long long)total,
            (unsigned long)(total<=souls?souls-total:0),unavailable?unavailable:"",
            unavailable&&limitation?"\n":"",limitation?limitation:"");
        d.quantity_controls=merchant.purchaseLimit(index)>1;
        d.choice_count=2;
        std::snprintf(d.choices[0],sizeof(d.choices[0]),"Buy x%u",amount);
        std::snprintf(d.choices[1],sizeof(d.choices[1]),"Back");
    }
    ui.setDialogue(d);
}
bool BurgSeamModule::merchantAction(GameRuntime& rt,const ds::ui::UIAction& action) {
    auto& map=session(rt);
    auto& persistent=persistentSession(rt);
    auto& ui=dualScreen(rt);
    auto& merchant=map.merchant;if(!merchant.active())return false;
    if(action.type!=ds::ui::UIActionType::DialogueLess && action.type!=ds::ui::UIActionType::DialogueMore &&
       action.type!=ds::ui::UIActionType::DialogueCancel && action.type!=ds::ui::UIActionType::DialogueAdvance &&
       action.type!=ds::ui::UIActionType::DialogueChoice)return false;
    if(!merchant.acceptInput(action.serial))return true;
    if(!merchantInRange(rt,false)){merchant.close();publishMerchant(rt);return true;}
    using Stage=Merchant::Stage;
    if(action.type==ds::ui::UIActionType::DialogueLess)merchant.adjust(-1);
    else if(action.type==ds::ui::UIActionType::DialogueMore)merchant.adjust(1);
    else if(action.type==ds::ui::UIActionType::DialogueCancel) {
        if(merchant.stage()==Stage::Menu)merchant.leave(persistent.progression);else merchant.back();
    }
    else if(action.type==ds::ui::UIActionType::DialogueAdvance && merchant.stage()==Stage::Talk)
        merchant.advance(persistent.progression,map.merchant_dialogue.lineCount(merchant.state()));
    else if(action.type==ds::ui::UIActionType::DialogueChoice) {
        if(merchant.stage()==Stage::Confirm && action.slot==0) {
            const auto index=merchant.selected();const auto before=persistent.progression.souls();
            const auto result=merchant.confirm(persistent.progression);
            logf("Merchant purchase row=%lu result=%u souls=%lu->%lu stock=%u",(unsigned long)merchant.item(index)->row,unsigned(result),(unsigned long)before,(unsigned long)persistent.progression.souls(),merchant.remaining(index,persistent.progression));
            if(result==Merchant::Purchase::Bought)ui.postMessage("Item purchased",2);
            else ui.postMessage(result==Merchant::Purchase::NoSouls?"Not enough souls":result==Merchant::Purchase::SoldOut?"Sold out":"Purchase not applied",2,true);
        } else if(merchant.stage()==Stage::Menu && action.slot==2)merchant.leave(persistent.progression);
        else merchant.choose(action.slot,persistent.progression);
    } else return false;
    saveProgression(rt,false);publishMerchant(rt);return true;
}
} // namespace ds::runtime
