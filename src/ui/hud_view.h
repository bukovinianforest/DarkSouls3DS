// Upper-screen HUD helpers that need engine math (the view itself is in ui_views.h).
#pragma once

#include "../engine/math3d.h"
#include <cstdint>

namespace ds::ui {
struct HudState;
class UiDrawList;
// Presentation only. Receives accepted HP deltas; never changes combat state.
// Three-second damage numbers and delayed trails are compact 3DS UI policy.
class HealthFeedback {
public:
    void reset() { trail_=damage_=left_=0; }
    void hit(float before, float after);
    void advance(float dt, float hp);
    bool visible() const { return left_>0; }
    float trail() const { return trail_; }
    float damage() const { return visible()?damage_:0; }
private:
    float trail_=0,damage_=0,left_=0;
};
// Minimal world-projected projectile visual until original FFX 5001 is supported.
void drawProjectileLines(const HudState& state,UiDrawList& out);

// World point -> top-screen pixel (0..399 x 0..239) for a camera `view` matrix (math3d.h
// viewMatrix) and the renderer's vertical field of view. False behind the camera (or nearer than
// znear) or off screen.
bool projectToTopScreen(const Mat4& view, float fovy_deg, const Vec3& world, int* x, int* y, float znear = 0.1f);

// Build-ups on the player (PlayerStatusSnapshot::ailment_kind and the bits of ailments_active).
inline const char* ailmentName(uint8_t kind) {
    constexpr const char* names[]={"Poison","Toxic","Bleeding","Curse"};
    return names[kind&3];
}
constexpr unsigned kAilmentTextBytes=32;
// The running ones, comma separated, into out[kAilmentTextBytes]; returns out.
inline const char* ailmentsActiveText(uint8_t active,char* out) {
    constexpr const char* names[]={"Poisoned","Toxic","Bleeding",""}; // a curse kills at once, it never runs
    unsigned n=0;
    for(unsigned k=0;k<3;++k)if((active>>k)&1) {
        if(n){out[n++]=',';out[n++]=' ';}
        for(const char* c=names[k];*c;++c)out[n++]=*c;
    }
    out[n]=0;return out;
}
}  // namespace ds::ui
