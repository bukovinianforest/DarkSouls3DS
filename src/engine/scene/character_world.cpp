#include "character_world.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>

#include "../core/finite.h"

namespace ds {

void quatFromYaw(float yaw, float out[4]) {
    out[0] = 0.0f;
    out[1] = std::sin(yaw * 0.5f);
    out[2] = 0.0f;
    out[3] = std::cos(yaw * 0.5f);
}

Mat34 transformMatrix(const CharTransform& t) {
    float p[3] = {t.position.x, t.position.y, t.position.z};
    Mat34 m = mat34FromTq(p, t.rotation);
    for (int r = 0; r < 3; r++)
        for (int c = 0; c < 3; c++) m.m[r][c] *= t.scale;
    return m;
}

struct CharacterWorld::Model {
    const CharacterData* data = nullptr;
    int anim_model = -1;
    char name[16] = {};
};

struct CharacterWorld::Instance {
    uint16_t gen = 1;
    bool live = false;
    bool user_visible = true;
    bool on_screen = false;
    int16_t model = -1;
    AnimHandle anim;
    const Mat34* external_skin = nullptr;
    CharTransform xf;
    uint32_t disp_mask = 0;
    uint32_t draw_groups[4] = {};
    float distance = 0.0f;
    char name[32] = {};
};

uint32_t CharacterWorld::memoryBytes() const {
    return (slots_?sizeof(Instance)*max_instances_:0)+(models_?sizeof(Model)*max_models_:0);
}

bool CharacterWorld::init(AnimationSystem* anim, uint32_t max_instances, uint32_t max_models) {
    shutdown();
    if (!anim || !anim->initialized() || max_instances == 0 || max_instances > handle_slots::kMaxSlots || max_models == 0) return false;
    slots_ = static_cast<Instance*>(malloc(sizeof(Instance) * max_instances));
    models_ = static_cast<Model*>(malloc(sizeof(Model) * max_models));
    if (!slots_ || !models_) {
        free(slots_);
        free(models_);
        slots_ = nullptr;
        models_ = nullptr;
        return false;
    }
    for (uint32_t i = 0; i < max_instances; i++) new (&slots_[i]) Instance();
    for (uint32_t i = 0; i < max_models; i++) new (&models_[i]) Model();
    anim_ = anim;
    max_instances_ = max_instances;
    max_models_ = max_models;
    live_ = 0;
    return true;
}

void CharacterWorld::shutdown() {
    if (slots_ && anim_)
        for (uint32_t i = 0; i < max_instances_; i++)
            if (slots_[i].live) anim_->destroy(slots_[i].anim);
    if (models_ && anim_ && anim_->initialized())
        for (uint32_t i = 0; i < max_models_; i++)
            if (models_[i].data) anim_->unregisterModel(models_[i].anim_model);
    free(slots_);
    free(models_);
    slots_ = nullptr;
    models_ = nullptr;
    anim_ = nullptr;
    max_instances_ = max_models_ = live_ = 0;
}

int CharacterWorld::addModel(const CharacterData* data, const char* name) {
    if (!slots_ || !data) return -1;
    for (uint32_t m = 0; m < max_models_; m++) {
        if (models_[m].data) continue;
        int am = anim_->registerModel(data);
        if (am < 0) return -1;
        models_[m].data = data;
        models_[m].anim_model = am;
        snprintf(models_[m].name, sizeof(models_[m].name), "%s", name ? name : "");
        return int(m);
    }
    return -1;
}

void CharacterWorld::removeModel(int model) {
    if (!modelValid(model)) return;
    for (uint32_t i = 0; i < max_instances_; i++)
        if (slots_[i].live && slots_[i].model == model) destroy(handleOf(i));
    anim_->unregisterModel(models_[model].anim_model);
    models_[model] = Model();
}

int CharacterWorld::findModel(const char* name) const {
    if (!models_ || !name) return -1;
    for (uint32_t m = 0; m < max_models_; m++)
        if (models_[m].data && !strncmp(models_[m].name, name, sizeof(models_[m].name))) return int(m);
    return -1;
}

bool CharacterWorld::modelValid(int model) const {
    return models_ && model >= 0 && uint32_t(model) < max_models_ && models_[model].data;
}

int CharacterWorld::animationModel(int model) const { return modelValid(model) ? models_[model].anim_model : -1; }

const CharacterData* CharacterWorld::modelData(int model) const { return modelValid(model) ? models_[model].data : nullptr; }

CharHandle CharacterWorld::handleOf(uint32_t slot) const {
    return handle_slots::handleOf<CharHandle>(slots_, slot);
}

CharacterWorld::Instance* CharacterWorld::get(CharHandle h) {
    return const_cast<Instance*>(static_cast<const CharacterWorld*>(this)->get(h));
}

const CharacterWorld::Instance* CharacterWorld::get(CharHandle h) const {
    return handle_slots::find(static_cast<const Instance*>(slots_), max_instances_, h);
}

CharHandle CharacterWorld::create(int model, const CharTransform& t) {
    if (!modelValid(model)) return CharHandle();
    for (uint32_t i = 0; i < max_instances_; i++) {
        Instance& in = slots_[i];
        if (in.live) continue;
        AnimHandle a = anim_->create(models_[model].anim_model);
        if (!a) return CharHandle();
        handle_slots::acquire(in);
        in.model = int16_t(model);
        in.anim = a;
        live_++;
        CharHandle h = handleOf(i);
        if (!setTransform(h, t)) in.xf = CharTransform();  // invalid input -> identity at the origin
        return h;
    }
    return CharHandle();
}

void CharacterWorld::destroy(CharHandle h) {
    Instance* in = get(h);
    if (!in) return;
    anim_->destroy(in->anim);
    handle_slots::release(*in);
    live_--;
}

bool CharacterWorld::valid(CharHandle h) const { return get(h) != nullptr; }

CharHandle CharacterWorld::handleAt(uint32_t i) const {
    return (slots_ && i < max_instances_ && slots_[i].live) ? handleOf(i) : CharHandle();
}

bool CharacterWorld::setTransform(CharHandle h, const CharTransform& t) {
    Instance* in = get(h);
    if (!in || !isFinite(t.position) || !isFinite(t.scale) || !(t.scale > 0.0f)) return false;
    CharTransform x = t;
    float n = 0;
    for (float c : x.rotation) {
        if (!isFinite(c)) return false;
        n += c * c;
    }
    if (!(n > 1e-12f)) return false;
    float inv = 1.0f / std::sqrt(n);
    for (float& c : x.rotation) c *= inv;
    in->xf = x;
    return true;
}

bool CharacterWorld::getTransform(CharHandle h, CharTransform* out) const {
    const Instance* in = get(h);
    if (!in) return false;
    *out = in->xf;
    return true;
}

bool CharacterWorld::setPosition(CharHandle h, const Vec3& p) {
    Instance* in = get(h);
    if (!in || !isFinite(p)) return false;
    in->xf.position = p;
    return true;
}

bool CharacterWorld::setRotation(CharHandle h, const float q[4]) {
    const Instance* in = get(h);
    if (!in) return false;
    CharTransform t = in->xf;
    memcpy(t.rotation, q, sizeof(t.rotation));
    return setTransform(h, t);
}

bool CharacterWorld::setYaw(CharHandle h, float yaw) {
    if (!isFinite(yaw)) return false;
    float q[4];
    quatFromYaw(yaw, q);
    return setRotation(h, q);
}

bool CharacterWorld::setScale(CharHandle h, float s) {
    Instance* in = get(h);
    if (!in || !isFinite(s) || !(s > 0.0f)) return false;
    in->xf.scale = s;
    return true;
}

bool CharacterWorld::setVisible(CharHandle h, bool visible) {
    Instance* in = get(h);
    if (!in) return false;
    in->user_visible = visible;
    return true;
}

bool CharacterWorld::setDisplayMask(CharHandle h, uint32_t mask) {
    Instance* in = get(h);
    if (!in) return false;
    in->disp_mask = mask;
    return true;
}

uint32_t CharacterWorld::displayMask(CharHandle h) const {
    const Instance* in = get(h);
    return in ? in->disp_mask : 0;
}

bool CharacterWorld::setExternalSkinMatrices(CharHandle h, const Mat34* skin, uint32_t bone_count) {
    Instance* in = get(h);
    if (!in) return false;
    const CharacterData* data = models_[in->model].data;
    if (skin && (!data || bone_count != data->bone_count)) return false;
    in->external_skin = skin;
    return true;
}

bool CharacterWorld::setDrawGroups(CharHandle h, const uint32_t groups[4]) {
    Instance* in = get(h);
    if (!in || !groups) return false;
    memcpy(in->draw_groups, groups, sizeof(in->draw_groups));
    return true;
}

bool CharacterWorld::setName(CharHandle h, const char* name) {
    Instance* in = get(h);
    if (!in) return false;
    snprintf(in->name, sizeof(in->name), "%s", name ? name : "");
    return true;
}

int CharacterWorld::model(CharHandle h) const {
    const Instance* in = get(h);
    return in ? in->model : -1;
}

AnimHandle CharacterWorld::animation(CharHandle h) const {
    const Instance* in = get(h);
    return in ? in->anim : AnimHandle();
}

bool CharacterWorld::visible(CharHandle h) const {
    const Instance* in = get(h);
    return in && in->user_visible;
}

bool CharacterWorld::onScreen(CharHandle h) const {
    const Instance* in = get(h);
    return in && in->on_screen;
}

float CharacterWorld::distance(CharHandle h) const {
    const Instance* in = get(h);
    return in ? in->distance : 0.0f;
}

const char* CharacterWorld::name(CharHandle h) const {
    const Instance* in = get(h);
    return in ? in->name : "";
}

bool CharacterWorld::worldBounds(CharHandle h, float mn[3], float mx[3]) const {
    const Instance* in = get(h);
    if (!in) return false;
    float r = models_[in->model].data->info->radius * in->xf.scale;
    const Vec3& p = in->xf.position;
    mn[0] = p.x - r; mn[1] = p.y - r; mn[2] = p.z - r;
    mx[0] = p.x + r; mx[1] = p.y + r; mx[2] = p.z + r;
    return true;
}

bool CharacterWorld::boneWorldTransform(CharHandle h, int bone, Mat34* out) const {
    const Instance* in = get(h);
    Mat34 local;
    if (!in || !anim_->boneModelTransform(in->anim, bone, &local)) return false;
    *out = mul34(transformMatrix(in->xf), local);
    return true;
}

uint32_t CharacterWorld::updateVisibility(const CharView& v) {
    if (!slots_) return 0;
    uint32_t n = 0;
    for (uint32_t i = 0; i < max_instances_; i++) {
        Instance& in = slots_[i];
        if (!in.live) continue;
        float mn[3], mx[3];
        worldBounds(handleOf(i), mn, mx);
        float r = (mx[0] - mn[0]) * 0.5f;
        in.distance = length(in.xf.position - v.eye);
        const uint32_t* g = in.draw_groups;
        bool groups = !v.use_draw_groups || !(g[0] | g[1] | g[2] | g[3]) ||
                      ((g[0] & v.draw_groups[0]) | (g[1] & v.draw_groups[1]) | (g[2] & v.draw_groups[2]) |
                       (g[3] & v.draw_groups[3]));
        in.on_screen = in.user_visible && groups && in.distance - r < v.draw_distance && v.frustum.intersectsAabb(mn, mx);
        float px = 2.0f * r * v.px_per_unit / (in.distance > 0.1f ? in.distance : 0.1f);
        anim_->setLodInput(in.anim, in.on_screen, px);
        n += in.on_screen ? 1 : 0;
    }
    return n;
}

uint32_t CharacterWorld::buildDrawList(CharDrawItem* out, uint32_t max) const {
    if (!slots_) return 0;
    uint32_t n = 0;
    for (uint32_t i = 0; i < max_instances_ && n < max; i++) {
        const Instance& in = slots_[i];
        if (!in.live || !in.on_screen) continue;
        const Mat34* skin = in.external_skin ? in.external_skin : anim_->skinMatrices(in.anim);
        if (!skin) continue;
        out[n].model = in.model;
        out[n].world = transformMatrix(in.xf);
        out[n].skin = skin;
        out[n].disp_mask = in.disp_mask;
        out[n].distance = in.distance;
        n++;
    }
    return n;
}

}  // namespace ds
