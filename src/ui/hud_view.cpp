// Upper-screen HUD over the 3D view: lock-on marker, boss health bar, low-HP warning, messages.
#include "hud_view.h"

#include <cmath>
#include <algorithm>

#include "ui_layout.h"
#include "ui_views.h"
#include "ui_original_views.h"

namespace ds::ui {

using namespace layout;

void HealthFeedback::hit(float before,float after) {
    if(!std::isfinite(before)||!std::isfinite(after)||before<=0||after>=before)return;
    if(!visible())damage_=0;
    damage_=std::min(999999.0f,damage_+before-std::max(0.0f,after));
    trail_=std::max(before,visible()?trail_:0.0f);left_=3.0f;
}

void HealthFeedback::advance(float dt,float hp) {
    if(!std::isfinite(hp)||hp>trail_){reset();return;} // restored/healed actor
    if(!std::isfinite(dt)||dt<=0)return;
    left_=std::max(0.0f,left_-dt);
    if(left_<2.4f)trail_=std::max(std::max(0.0f,hp),trail_-dt*std::max(1.0f,trail_)*2.0f);
    if(!visible())reset();
}

void drawProjectileLines(const HudState& h,UiDrawList& out) {
    if(h.precision_aim) {
        out.rect(193,120,4,1,0xFFECECECu);out.rect(204,120,4,1,0xFFECECECu);
        out.rect(200,113,1,4,0xFFECECECu);out.rect(200,124,1,4,0xFFECECECu);
        out.rect(200,120,1,1,0xFFECECECu);
    }
    for(unsigned i=0;i<h.projectile_count && i<HudState::kProjectiles;++i) {
        const auto& p=h.projectiles[i];
        int n=std::abs(int(p.x1)-p.x0)+std::abs(int(p.y1)-p.y0);n=n<1?1:n>24?24:n;
        for(int k=0;k<=n;++k)out.rect(p.x0+(p.x1-p.x0)*k/n,p.y0+(p.y1-p.y0)*k/n,2,2,0xFFBDD9E7u);
    }
}

void buildHud(const UiModel& m, UiDrawList& out) {
    const HudState& h = m.hud;
    drawProjectileLines(h,out);
    const auto& ailment=m.status.ailment_buildup;
    const bool building=ailment.supported && ailment.value>0;
    if(m.status.ailments_active) {
        char text[kAilmentTextBytes];
        out.text(150,building?112:126,ailmentsActiveText(m.status.ailments_active,text),kText);
    }
    if(building) {
        out.text(150,126,ailmentName(m.status.ailment_kind),kText);
        drawBar(out,148,140,104,5,ailment.value,ailment.max,0xFF82004Bu);
    }
    if(m.status.humanity.supported) {
        Line amount;amount.add("Humanity ").num(m.status.humanity.value);
        out.text(8,8,amount.c_str(),kText);
    }
    if (h.hp.supported) {
        out.text(276, 8, "HP", kText);
        drawBar(out, 296, 9, original::gaugeLength(96, h.hp.max, original::kHpGaugeFullAt), 5, h.hp.value, h.hp.max, kHp);
    }
    if (h.stamina.supported) {
        out.text(276, 20, "ST", kText);
        drawBar(out, 296, 21, original::gaugeLength(96, h.stamina.max, original::kStaminaGaugeFullAt), 5, h.stamina.value, h.stamina.max, kStamina);
    }
    if (h.recovery_visible) {
        out.rect(h.recovery_x - 5, h.recovery_y - 2, 11, 4, 0xFF50B040u);
        out.rect(h.recovery_x - 2, h.recovery_y - 6, 4, 12, 0xFF80DF70u);
    }
    if (h.loot_visible) {
        out.rect(h.loot_x - 4, h.loot_y - 1, 9, 3, 0xFFE4D0B0u);
        out.rect(h.loot_x - 1, h.loot_y - 5, 3, 10, 0xFFFFF0D8u);
    }
    if (h.lock_on) {
        // A small bracketed square; drawn with rectangles so it needs no texture.
        const int x = h.lock_x, y = h.lock_y;
        out.rect(x - 6, y - 6, 4, 1, kText), out.rect(x - 6, y - 6, 1, 4, kText);
        out.rect(x + 3, y - 6, 4, 1, kText), out.rect(x + 6, y - 6, 1, 4, kText);
        out.rect(x - 6, y + 6, 4, 1, kText), out.rect(x - 6, y + 3, 1, 4, kText);
        out.rect(x + 3, y + 6, 4, 1, kText), out.rect(x + 6, y + 3, 1, 4, kText);
        out.rect(x - 1, y - 1, 3, 3, kAccent);
    }
    for(unsigned i=0;i<h.enemy_count&&i<HudState::kMaxEnemyBars;++i) {
        const auto& e=h.enemies[i];
        if(!e.hp.supported||e.hp.max<=0)continue;
        out.rect(e.x-21,e.y-1,42,5,kHudBack);
        drawBar(out,e.x-20,e.y,40,3,e.trail,e.hp.max,kAccent);
        if(e.hp.value>0)out.rect(e.x-20,e.y,int(int64_t(40)*e.hp.value/e.hp.max),3,kHp);
        if(e.damage>0){Line n;n.num(e.damage);out.textRight(e.x+20,e.y-11,n.c_str(),kText);}
    }
    if (h.boss_visible) {
        out.rect(kBossBarX - 4, kBossBarY - 16, kBossBarW + 8, kBossBarH + 22, kHudBack);
        out.text(kBossBarX, kBossBarY - 12, h.boss_name[0] ? h.boss_name : "Boss", kText, kBossBarW);
        drawBar(out,kBossBarX,kBossBarY,kBossBarW,kBossBarH,h.boss_trail,h.boss_hp_max,kAccent);
        if(h.boss_hp>0&&h.boss_hp_max>0)out.rect(kBossBarX,kBossBarY,int(int64_t(kBossBarW)*h.boss_hp/h.boss_hp_max),kBossBarH,kBoss);
        if(h.boss_damage>0){Line n;n.num(h.boss_damage);out.textRight(kBossBarX+kBossBarW,kBossBarY-12,n.c_str(),kText);}
    }
    if (h.boss2_visible) {
        const int y = kBossBarY - (h.boss_visible ? kBossBarH + 24 : 0);
        out.rect(kBossBarX - 4, y - 16, kBossBarW + 8, kBossBarH + 22, kHudBack);
        out.text(kBossBarX, y - 12, h.boss2_name[0] ? h.boss2_name : "Boss", kText, kBossBarW);
        drawBar(out,kBossBarX,y,kBossBarW,kBossBarH,h.boss2_trail,h.boss2_hp_max,kAccent);
        if(h.boss2_hp>0&&h.boss2_hp_max>0)out.rect(kBossBarX,y,int(int64_t(kBossBarW)*h.boss2_hp/h.boss2_hp_max),kBossBarH,kBoss);
        if(h.boss2_damage>0){Line n;n.num(h.boss2_damage);out.textRight(kBossBarX+kBossBarW,y-12,n.c_str(),kText);}
    }
    if (m.low_hp) {
        out.rect(6, 6, 60, 14, kHudBack);
        out.text(10, 9, "LOW HP", kWarning);
    }
    if (m.message[0]) {
        const int w = textWidth(m.message) + 16;
        const int x = (kTopWidth - (w > kTopWidth - 8 ? kTopWidth - 8 : w)) / 2;
        out.rect(x, 150, w > kTopWidth - 8 ? kTopWidth - 8 : w, 20, kHudBack);
        out.rect(x, 169, w > kTopWidth - 8 ? kTopWidth - 8 : w, 1, m.message_warning ? kWarning : kAccent);
        out.text(x + 8, 156, m.message, m.message_warning ? kWarning : kText, kTopWidth - 24);
    }
}

bool projectToTopScreen(const Mat4& view, float fovy_deg, const Vec3& p, int* x, int* y, float znear) {
    const float vx = view.m[0][0] * p.x + view.m[0][1] * p.y + view.m[0][2] * p.z + view.m[0][3];
    const float vy = view.m[1][0] * p.x + view.m[1][1] * p.y + view.m[1][2] * p.z + view.m[1][3];
    const float vz = view.m[2][0] * p.x + view.m[2][1] * p.y + view.m[2][2] * p.z + view.m[2][3];
    if (!(-vz >= znear)) return false;  // behind the camera (also rejects NaN)
    const float t = std::tan(fovy_deg * 0.5f * 3.14159265358979f / 180.0f);
    if (!(t > 0.0f)) return false;
    const float aspect = float(kTopWidth) / float(kTopHeight);
    const float nx = vx / (-vz * t * aspect), ny = vy / (-vz * t);
    if (!(nx >= -1.0f && nx <= 1.0f && ny >= -1.0f && ny <= 1.0f)) return false;
    int sx = int((nx + 1.0f) * 0.5f * kTopWidth), sy = int((1.0f - ny) * 0.5f * kTopHeight);
    *x = sx < kTopWidth ? sx : kTopWidth - 1;
    *y = sy < kTopHeight ? sy : kTopHeight - 1;
    return true;
}

}  // namespace ds::ui
