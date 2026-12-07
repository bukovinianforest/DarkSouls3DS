#include "lighting/lighting_sampler.h"

#include <cmath>
#include <cstring>

namespace ds {
namespace lighting {

void shAddDirectional(float sh[3][4], const float rgb[3], const Vec3& to_light, float scale) {
    for (int c = 0; c < 3; c++) {
        const float k = rgb[c] * scale;
        sh[c][0] += 0.5f * k * to_light.x;
        sh[c][1] += 0.5f * k * to_light.y;
        sh[c][2] += 0.5f * k * to_light.z;
        sh[c][3] += 0.25f * k;
    }
}

float pointAttenuation(float distance, float fade_begin, float fade_end) {
    if (!(distance < fade_end)) return 0.0f;
    if (distance <= fade_begin) return 1.0f;
    return (fade_end - distance) / (fade_end - fade_begin);  // fade_end > distance > fade_begin here
}

int selectPointLights(const dsl::PointLightRecord* lights, uint32_t count, const Vec3& p, int max_lights,
                      PointSample out[kMaxPointLights], uint32_t* considered) {
    if (max_lights > kMaxPointLights) max_lights = kMaxPointLights;
    int n = 0;
    uint32_t tested = 0;
    for (uint32_t i = 0; i < count && max_lights > 0; i++) {
        const dsl::PointLightRecord& l = lights[i];
        const Vec3 d(l.pos[0] - p.x, l.pos[1] - p.y, l.pos[2] - p.z);
        const float r = l.fade_end;
        if (std::fabs(d.x) >= r || std::fabs(d.y) >= r || std::fabs(d.z) >= r) continue;  // box reject
        tested++;
        const float dist = std::sqrt(dot(d, d));
        const float w = pointAttenuation(dist, l.fade_begin, l.fade_end);
        if (w <= 0.0f) continue;
        float cmax = l.color[0] > l.color[1] ? l.color[0] : l.color[1];
        cmax = cmax > l.color[2] ? cmax : l.color[2];
        const float s = w * cmax;
        if (n == max_lights && !(s > out[n - 1].strength)) continue;
        // insertion into the sorted list (strongest first, earlier index first on ties)
        int at = n < max_lights ? n : max_lights - 1;
        while (at > 0 && s > out[at - 1].strength) {
            out[at] = out[at - 1];
            at--;
        }
        PointSample& o = out[at];
        o.index = i;
        o.weight = w;
        o.strength = s;
        o.to_light = dist > 0.01f ? d * (1.0f / dist) : Vec3(0, 1, 0);
        if (n < max_lights) n++;
    }
    if (considered) *considered = tested;
    return n;
}

void zoneFromRecord(const dsl::CharLightRecord& r, ZoneLight* out) {
    memcpy(out->sh, r.sh, sizeof(out->sh));
    memcpy(out->env_scale, r.env_scale, sizeof(out->env_scale));
    memcpy(out->key_dir, r.key_dir, sizeof(out->key_dir));
    memcpy(out->key_color, r.key_color, sizeof(out->key_color));
}

void lerpZone(const ZoneLight& a, const ZoneLight& b, float t, ZoneLight* out) {
    t = t < 0 ? 0 : (t > 1 ? 1 : t);
    const float* pa = &a.sh[0][0];
    const float* pb = &b.sh[0][0];
    float* po = &out->sh[0][0];
    for (int i = 0; i < 12; i++) po[i] = pa[i] + (pb[i] - pa[i]) * t;
    for (int k = 0; k < 3; k++) {
        out->env_scale[k] = a.env_scale[k] + (b.env_scale[k] - a.env_scale[k]) * t;
        out->key_color[k] = a.key_color[k] + (b.key_color[k] - a.key_color[k]) * t;
    }
    Vec3 d(a.key_dir[0] + (b.key_dir[0] - a.key_dir[0]) * t, a.key_dir[1] + (b.key_dir[1] - a.key_dir[1]) * t,
           a.key_dir[2] + (b.key_dir[2] - a.key_dir[2]) * t);
    const float len = length(d);
    if (len > 1e-3f) d = d * (1.0f / len);
    else d = Vec3(b.key_dir[0], b.key_dir[1], b.key_dir[2]);
    out->key_dir[0] = d.x;
    out->key_dir[1] = d.y;
    out->key_dir[2] = d.z;
}

void composeCharacterLight(const ZoneLight& zone, const float env_sh[3][4], const dsl::PointLightRecord* lights,
                           const PointSample* samples, int sample_count, CharacterLight* out) {
    for (int c = 0; c < 3; c++)
        for (int k = 0; k < 4; k++) out->sh[c][k] = zone.sh[c][k] + zone.env_scale[c] * env_sh[c][k];
    for (int i = 0; i < sample_count; i++)
        shAddDirectional(out->sh, lights[samples[i].index].color, samples[i].to_light, samples[i].weight);
    memcpy(out->key_dir, zone.key_dir, sizeof(out->key_dir));
    memcpy(out->key_color, zone.key_color, sizeof(out->key_color));
}

}  // namespace lighting
}  // namespace ds
