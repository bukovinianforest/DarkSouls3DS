#include "renderer.h"
#include "character_material.h"
#include "draw_ranges.h"
#include "world_projection_3ds.h"
#include "lighting/lighting_system.h"
#include "world_material.h"

#include <cmath>
#include <cstring>

#include <tex3ds.h>

#include <cstdio>
#include <cstdlib>
#include <malloc.h>

#include "skinned_shader_shbin.h"
#include "world_shader_shbin.h"
#include "world_psx_shader_shbin.h"
#include "skinned_psx_shader_shbin.h"
#include "citro3d_fast_draw_3ds.h"
#include "citro3d_queue_3ds.h"

extern "C" {
extern u32 __ctru_linear_heap, __ctru_linear_heap_size;
}

namespace ds {

gxCmdQueue_s* g_citro3d_queue = nullptr;

namespace {

// The flush C3D_FrameEnd(0) performs before the GPU reads a frame: the whole linear heap.
void flushLinearHeap() {
    GSPGPU_FlushDataCache(reinterpret_cast<const void*>(uintptr_t(__ctru_linear_heap)), __ctru_linear_heap_size);
}

constexpr u32 displayTransferFlags(bool rgb565,bool dither=false) {
    return GX_TRANSFER_FLIP_VERT(0) | GX_TRANSFER_OUT_TILED(0) | GX_TRANSFER_RAW_COPY(0) |
           GX_TRANSFER_IN_FORMAT(dither ? GX_TRANSFER_FMT_RGB5A1 : (rgb565 ? GX_TRANSFER_FMT_RGB565 : GX_TRANSFER_FMT_RGBA8)) |
           GX_TRANSFER_OUT_FORMAT(GX_TRANSFER_FMT_RGB8) | GX_TRANSFER_SCALING(GX_TRANSFER_SCALE_NO);
}

// Combiner setups (see shaders/world.v.pica: primary = vertex colour * ambient * 0.5; lightmaps are
// pre-halved by the converter, so every setup ends with a x2 scale).
enum TexEnvSetup { kEnvLightmap = 0, kEnvBlend2 = 1, kEnvDiffuse = 2, kEnvUnlit = 3 };

int envSetupFor(uint8_t material_type) {
    switch (material_type) {
        case dsf::kMatLightmap: return kEnvLightmap;
        case dsf::kMatLightmapBlend2: return kEnvBlend2;
        case dsf::kMatUnlit: return kEnvUnlit;
        default: return kEnvDiffuse;
    }
}

void toC3D(const Mat4& m, C3D_Mtx* out) {
    for (int i = 0; i < 4; i++) {
        out->r[i].x = m.m[i][0];
        out->r[i].y = m.m[i][1];
        out->r[i].z = m.m[i][2];
        out->r[i].w = m.m[i][3];
    }
}

}  // namespace

bool Renderer::setDiagnostics(const RenderDebugSettings& settings) {
#if DS_RENDER_DIAGNOSTICS
    if(unsigned(settings.mode)>unsigned(RenderDebugMode::DrawGroups))return false;
    debug_=settings;return true;
#else
    (void)settings;return false;
#endif
}

bool Renderer::init(bool rgb565) { return init(rgb565,RenderStyleSettings()); }

bool Renderer::init(bool rgb565, const RenderStyleSettings& style, bool source_tone) {
    style_=style;
    if(unsigned(style_.style)>unsigned(RenderStyle::PsxStrong))style_=RenderStyleSettings();
    if(!finiteRenderFloat(style_.snap_pixels) || style_.snap_pixels<=0)style_.snap_pixels=1.0f;
    style_.snap_pixels=std::fmax(0.25f,std::fmin(2.0f,style_.snap_pixels));
    if(!finiteRenderFloat(style_.fog_strength))style_.fog_strength=1.2f;
    style_.fog_strength=std::fmax(.5f,std::fmin(3.0f,style_.fog_strength));
    for(float& v:style_.fog_color)v=finiteRenderFloat(v) ? std::fmax(0.0f,std::fmin(1.0f,v)) : 0.0f;
    if(style_.color_depth!=12 && style_.color_depth!=15 && style_.color_depth!=24)style_.color_depth=24;
    rgb565_ = rgb565;
    // The restored source Burg roster reached1386 draws/25 visible characters
    // and exhausted512 KiB in native GPUCMD_AddInternal. Reserve1 MiB for the
    // same complete draw list; the existing streaming budget accounts for this
    // additional linear owner. Never drop required actors or draws to fit it.
    if (!C3D_Init(C3D_DEFAULT_CMDBUF_SIZE * 4)) return false;
    c3d_ready_ = true;
    fast_layout_ok_ = Citro3dFastDraw::verifyLayout();
    if((style_.screenDither() || (!style_.enabled() && source_tone)) &&
       !screen_dither_.init(style_.screenDither()))return false;
    target_ = C3D_RenderTargetCreate(240, 400, style_.screenDither() ? GPU_RB_RGBA5551 :
                                   (rgb565 ? GPU_RB_RGB565 : GPU_RB_RGBA8),
                                   screen_dither_.active() ? C3D_DEPTHTYPE(-1) : C3D_DEPTHTYPE(GPU_RB_DEPTH24_STENCIL8));
    if (!target_) return false;
    C3D_RenderTargetSetOutput(target_, GFX_TOP, GFX_LEFT, displayTransferFlags(rgb565,style_.screenDither()));

    dvlb_ = style_.enabled() && style_.snap ? DVLB_ParseFile((u32*)world_psx_shader_shbin, world_psx_shader_shbin_size)
        : DVLB_ParseFile((u32*)world_shader_shbin, world_shader_shbin_size);
    if (!dvlb_) return false;
    shaderProgramInit(&program_);
    shaderProgramSetVsh(&program_, &dvlb_->DVLE[0]);
    C3D_BindProgram(&program_);
    loc_snap_=shaderInstanceGetUniformLocation(program_.vertexShader,"psxSnap");
    loc_mvp_ = shaderInstanceGetUniformLocation(program_.vertexShader, "mvp");
    loc_uv_ = shaderInstanceGetUniformLocation(program_.vertexShader, "uvScale");
    loc_sh_[0] = shaderInstanceGetUniformLocation(program_.vertexShader, "shR");
    loc_sh_[1] = shaderInstanceGetUniformLocation(program_.vertexShader, "shG");
    loc_sh_[2] = shaderInstanceGetUniformLocation(program_.vertexShader, "shB");
    loc_world_key_dir_ = shaderInstanceGetUniformLocation(program_.vertexShader,"keyDirection");
    loc_world_key_color_ = shaderInstanceGetUniformLocation(program_.vertexShader,"keyColor");

    // PSX styling applies to the environment. Characters retain the Standard shader.
    skin_dvlb_ = DVLB_ParseFile((u32*)skinned_shader_shbin, skinned_shader_shbin_size);
    if (!skin_dvlb_) return false;
    shaderProgramInit(&skin_program_);
    shaderProgramSetVsh(&skin_program_, &skin_dvlb_->DVLE[0]);
    sk_mvp_ = shaderInstanceGetUniformLocation(skin_program_.vertexShader, "mvp");
    sk_uv_ = shaderInstanceGetUniformLocation(skin_program_.vertexShader, "uvScale");
    sk_sh_[0] = shaderInstanceGetUniformLocation(skin_program_.vertexShader, "shR");
    sk_sh_[1] = shaderInstanceGetUniformLocation(skin_program_.vertexShader, "shG");
    sk_sh_[2] = shaderInstanceGetUniformLocation(skin_program_.vertexShader, "shB");
    sk_dqs_ = shaderInstanceGetUniformLocation(skin_program_.vertexShader, "dqScale");
    sk_dqo_ = shaderInstanceGetUniformLocation(skin_program_.vertexShader, "dqOffset");
    sk_bones_ = shaderInstanceGetUniformLocation(skin_program_.vertexShader, "bones");
    sk_key_ = shaderInstanceGetUniformLocation(skin_program_.vertexShader, "keyColor");
    C3D_BindProgram(&program_);
    fade_quad_ = static_cast<int16_t*>(linearAlloc(4 * 4 * sizeof(int16_t)));
    if (!fade_quad_) return false;
    static const int16_t kCorners[16] = {-1, -1, 0, 1, 1, -1, 0, 1, -1, 1, 0, 1, 1, 1, 0, 1};  // strip
    memcpy(fade_quad_, kCorners, sizeof(kCorners));
    GSPGPU_FlushDataCache(fade_quad_, sizeof(kCorners));
    return loc_mvp_ >= 0 && loc_uv_ >= 0 && loc_sh_[0] >= 0 && sk_mvp_ >= 0 && sk_bones_ >= 0 && sk_dqs_ >= 0 &&
           (!(style_.enabled() && style_.snap) || (loc_snap_>=0 && sk_dqo_>=0 && sk_key_>=0));
}

void Renderer::shutdown() {
    unbindScene();
    screen_dither_.shutdown();
    if (dvlb_) {
        shaderProgramFree(&program_);
        DVLB_Free(dvlb_);
        dvlb_ = nullptr;
    }
    if (skin_dvlb_) {
        shaderProgramFree(&skin_program_);
        DVLB_Free(skin_dvlb_);
        skin_dvlb_ = nullptr;
    }
    if (fade_quad_) linearFree(fade_quad_);
    fade_quad_ = nullptr;
    if (target_) C3D_RenderTargetDelete(target_);
    target_ = nullptr;
    if (c3d_ready_) C3D_Fini();
    c3d_ready_ = false;
    gfxSet3D(false);
}

bool Renderer::bindScene(const SceneData* scene, const char* texture_dir, const RenderSettings& settings) {
    if(settings.fog_depth!=FogDepthMode::Perspective && settings.fog_depth!=FogDepthMode::Linear)return false;
    allocation_trace_.clear();allocation_wait_trace_.clear();capacity_skips_=0;
    resource_trace_.clear();textures_.setTrace(&resource_trace_);
    scene_ = scene;
    settings_ = settings;
    tuning_.setMap(scene->info->map_id);
    const bool tuning_ready=renderlab::validAsset(tuning_.preset().asset);
    if(tuning_ready){material_ids_=static_cast<uint64_t*>(malloc(sizeof(uint64_t)*scene->material_count));
        material_states_=static_cast<renderlab::MaterialState*>(malloc(sizeof(renderlab::MaterialState)*scene->material_count));}
    if(tuning_ready && scene->material_count && (!material_ids_||!material_states_))return false;
    for(uint32_t i=0;material_ids_&&i<scene->material_count;++i){
        material_ids_[i]=renderlab::materialKey("world",scene->materials[i],scene->textures,scene->texture_count);
        material_states_[i]=renderlab::materialState(scene->materials[i],tuning_.material(material_ids_[i]));
    }
    deferred_capacity_ = scene->cell_count * 2 + 16;
    deferred_geometry_ = static_cast<void**>(malloc(sizeof(void*) * deferred_capacity_));
    if (!deferred_geometry_ || !textures_.init(scene, texture_dir)) return false;
    textures_.setStyleVariant(style_.textureVariant());
    setupFog();
    return true;
}

void Renderer::unbindScene() {
    stereo_half_=0;settings_.stereo_eye=0;
    setWorldLighting(nullptr);
    free(material_ids_);material_ids_=nullptr;free(material_states_);material_states_=nullptr;
    tune_world_source_=tune_char_source_=tune_world_built_=tune_char_built_=nullptr;
    fog_world_=fog_chars_=nullptr;
    flushDeferred();
    free(deferred_geometry_);
    deferred_geometry_ = nullptr;
    deferred_capacity_ = 0;
    if (scene_) textures_.shutdown();
    scene_ = nullptr;
}

bool Renderer::setWorldLighting(const LightingSystem* lighting) {
    free(world_zones_);free(world_fogs_);
    world_zones_=nullptr;world_fogs_=nullptr;world_lighting_=nullptr;world_fog_count_=0;
    if(!lighting || !scene_ || !lighting->ready() || !lighting->worldPartCount() || style_.enabled())return true;
    auto** zones=static_cast<const dsl::LightZone**>(calloc(scene_->part_count?scene_->part_count:1,sizeof(*world_zones_)));
    const uint32_t fog_count=lighting->fogCount();
    auto* fogs=static_cast<WorldFogCache*>(calloc(fog_count?fog_count:1,sizeof(WorldFogCache)));
    if(!zones || !fogs){free(zones);free(fogs);return false;}
    for(uint32_t i=0;i<scene_->part_count;++i)zones[i]=lighting->worldZone(scene_->parts[i].name);
    for(uint32_t i=0;i<fog_count;++i) {
        FogOverride source;
        fogs[i].active=lighting->worldFogRecord(uint16_t(i),&source);
        if(!fogs[i].active)continue;
        for(float& v:source.visibility)v=renderlab::fogVisibility(v,tuning_.active());
        for(unsigned c=0;c<3;++c)source.color[c]=renderlab::fogColor(source.color[c],c,tuning_.active());
        float values[256];fogLutArray(source.visibility,values);FogLut_FromArray(&fogs[i].lut,values);
        FogOverride background;
        if(lighting->worldFogRecord(uint16_t(i),&background,settings_.background_far)) {
            for(float& v:background.visibility)v=renderlab::fogVisibility(v,tuning_.active());
            fogLutArray(background.visibility,values);FogLut_FromArray(&fogs[i].background_lut,values);
        }
        fogs[i].color=uint32_t(source.color[0]*255)|(uint32_t(source.color[1]*255)<<8)|(uint32_t(source.color[2]*255)<<16);
    }
    world_zones_=zones;world_fogs_=fogs;world_fog_count_=fog_count;world_lighting_=lighting;
    return true;
}

void Renderer::setupFog() {
    if(style_.enabled() && style_.fog && scene_) {
        auto curve=engineFogCurve(settings_.fog_near,settings_.fog_far,scene_->info->fog_color);
        FogOverride base;memcpy(base.color,curve.color,sizeof(base.color));
        fogVisibilityLut(curve,settings_.znear,settings_.zfar,base.visibility,settings_.fog_depth);
        base.revision=1;styleFog(style_,base,&style_fallback_);
    }
    float data[256], visibility[kFogLutEntries];
    auto curve=engineFogCurve(settings_.fog_near,settings_.fog_far,scene_->info->fog_color);
    if(settings_.distance_fog)curve=distanceFogCurve(curve);
    if(settings_.fog_wall)curve=fogWallCurve(curve,settings_.fog_far);
    fogVisibilityLut(curve,settings_.znear,settings_.zfar,visibility,settings_.fog_depth);
    for(float& value:visibility)value=renderlab::fogVisibility(value,tuning_.active());
    fogLutArray(visibility,data);
    FogLut_FromArray(&fog_lut_, data);
}

void Renderer::setCharacterKeyLight(const float dir[3], const float color[3]) {
    has_key_ = dir && color;
    for (int k = 0; k < 3; k++) {
        key_dir_[k] = has_key_ ? dir[k] : 0.0f;
        key_color_[k] = has_key_ ? color[k] : 0.0f;
    }
}

void Renderer::clearCharacterKeyLight() { setCharacterKeyLight(nullptr, nullptr); }

void Renderer::setFogOverride(const FogOverride* world, const FogOverride* characters) {
    if(style_.enabled() && style_.fog) {
        if(world && (world!=source_world_ || world->revision!=source_world_rev_)) {
            const auto rev=style_world_.revision+1;
            styleFog(style_,*world,&style_world_);style_world_.revision=rev;source_world_=world;source_world_rev_=world->revision;
        }
        fog_world_=world ? &style_world_ : &style_fallback_;
    } else {fog_world_=world;}
    fog_chars_=characters ? characters : world; // Source fog, as in Standard character rendering.
    tune_world_source_=fog_world_;tune_char_source_=fog_chars_;
}

uint32_t Renderer::packFogColor(const float color[3]) {
    u32 c[3];
    for (int k = 0; k < 3; k++) {
        float v = color[k] < 0 ? 0 : (color[k] > 1 ? 1 : color[k]);
        c[k] = u32(v * 255);
    }
    return (c[2] << 16) | (c[1] << 8) | c[0];
}

uint32_t Renderer::fallbackFogColor()const{
    uint32_t c[3]{};
    for(unsigned k=0;k<3;++k)c[k]=uint32_t(renderlab::fogColor(scene_?scene_->info->fog_color[k]:0,k,tuning_.active())*255);
    return c[0]|(c[1]<<8)|(c[2]<<16);
}
void Renderer::rebuildWorldFog(){
    for(uint32_t i=0;world_lighting_&&i<world_fog_count_;++i){
        FogOverride source;if(!world_lighting_->worldFogRecord(uint16_t(i),&source))continue;
        for(float& v:source.visibility)v=renderlab::fogVisibility(v,tuning_.active());
        for(unsigned c=0;c<3;++c)source.color[c]=renderlab::fogColor(source.color[c],c,tuning_.active());
        float data[256];fogLutArray(source.visibility,data);FogLut_FromArray(&world_fogs_[i].lut,data);
        FogOverride background;
        if(world_lighting_->worldFogRecord(uint16_t(i),&background,settings_.background_far)) {
            for(float& v:background.visibility)v=renderlab::fogVisibility(v,tuning_.active());
            fogLutArray(background.visibility,data);FogLut_FromArray(&world_fogs_[i].background_lut,data);
        }
        world_fogs_[i].color=uint32_t(source.color[0]*255)|(uint32_t(source.color[1]*255)<<8)|(uint32_t(source.color[2]*255)<<16);
    }
}
void Renderer::refreshTuning(bool changed){
    const auto& v=tuning_.active();
    const bool fog_tuned=v.get(renderlab::Param::FogAmount)!=1||v.get(renderlab::Param::FogRed)!=0||
        v.get(renderlab::Param::FogGreen)!=0||v.get(renderlab::Param::FogBlue)!=0;
    if(changed&&scene_){
        setupFog();rebuildWorldFog();
        fog_world_built_=fog_chars_built_=nullptr;
        for(uint32_t i=0;material_states_&&i<scene_->material_count;++i)material_states_[i]=renderlab::materialState(scene_->materials[i],tuning_.material(material_ids_[i]));
        auto curve=engineFogCurve(settings_.fog_near,settings_.fog_far,scene_->info->fog_color);
        if(settings_.distance_fog)curve=distanceFogCurve(curve);
        if(settings_.fog_wall)curve=fogWallCurve(curve,settings_.fog_far);
        fogVisibilityLut(curve,settings_.znear,settings_.zfar,tuned_fallback_.visibility,settings_.fog_depth);
        for(float& value:tuned_fallback_.visibility)value=renderlab::fogVisibility(value,v);
        for(unsigned c=0;c<3;++c)tuned_fallback_.color[c]=renderlab::fogColor(curve.color[c],c,v);
        ++tuned_fallback_.revision;
    }
    auto adapt=[&](const FogOverride* source,FogOverride& output,const FogOverride*& built,uint32_t& rev)->const FogOverride*{
        if(!fog_tuned)return source;
        if(!source)return scene_?&tuned_fallback_:nullptr;
        if(changed||source!=built||source->revision!=rev){
            const uint32_t next=output.revision+1;output=*source;output.revision=next;
            for(float& value:output.visibility)value=renderlab::fogVisibility(value,v);
            for(unsigned c=0;c<3;++c)output.color[c]=renderlab::fogColor(output.color[c],c,v);
            built=source;rev=source->revision;
        }
        return &output;
    };
    fog_world_=adapt(tune_world_source_,tuned_world_,tune_world_built_,tune_world_rev_);
    fog_chars_=adapt(tune_char_source_,tuned_chars_,tune_char_built_,tune_char_rev_);
}
void Renderer::bindRgbGain(float gain){
    auto* env=C3D_GetTexEnv(4);C3D_TexEnvInit(env);
    if(gain==1)return;
    C3D_TexEnvSrc(env,C3D_RGB,GPU_PREVIOUS,GPU_CONSTANT,GPU_PREVIOUS);
    C3D_TexEnvFunc(env,C3D_RGB,GPU_MODULATE);
    const uint32_t factor=uint32_t(gain*.5f*255+.5f);
    C3D_TexEnvColor(env,0xff000000u|factor*0x010101u);
    C3D_TexEnvScale(env,C3D_RGB,GPU_TEVSCALE_2);
    // Alpha remains the default GPU_PREVIOUS, independent of RGB adjustment.
}

void Renderer::bindFog(const FogOverride* o, C3D_FogLut* lut, uint32_t* built, const FogOverride** built_ptr,
                       bool set_color) {
    if (o != *built_ptr || o->revision != *built) {
        float data[256];
        fogLutArray(o->visibility, data);
        FogLut_FromArray(lut, data);
        *built = o->revision;
        *built_ptr = o;
    }
    if (set_color) {
        C3D_FogColor(packFogColor(o->color));
        fog_color_overridden_ = true;
    }
    C3D_FogLutBind(lut);
}

void Renderer::flushDeferred() {
    for (uint32_t i = 0; i < deferred_count_; i++) {
        void* p=deferred_geometry_[i];const uint32_t size=linearGetSize(p);
        const uintptr_t address=reinterpret_cast<uintptr_t>(p);
        linearFree(p);
        ResourceEvent e;e.op=ResourceOp::Released;e.address=address;e.size=size;
        e.frame=allocation_frame_;e.tick=svcGetSystemTick();e.linear_free=linearSpaceFree();
        resource_trace_.record(e);
    }
    deferred_count_ = 0;
    if (scene_) textures_.flushDeferred();
}

void Renderer::waitIdle() {
    if (!target_) return;
    C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
    C3D_FrameEnd(0);
    C3D_FrameBegin(C3D_FRAME_SYNCDRAW);  // returns once the GPU has finished everything queued
    C3D_FrameEnd(0);
    flushDeferred();
}

float Renderer::waitGpu() {
    if (!g_citro3d_queue) return 0.0f;
    const u64 t0 = svcGetSystemTick();
    gxCmdQueueWait(g_citro3d_queue, -1);
    return float(svcGetSystemTick() - t0) / float(SYSCLOCK_ARM11 / 1000);
}

float Renderer::beginFrame() {
    ++allocation_frame_;resource_trace_.frame=allocation_frame_;
    // Before the frame opens (TextureCache::importAllowed). Memory that the deferred releases
    // free in this frame's flushDeferred serves the next retry.
    if (scene_) textures_.retryRefused();
    u64 t0 = svcGetSystemTick();
    C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
    textures_.setFrameOpen(true);
    float wait = float(svcGetSystemTick() - t0) / float(SYSCLOCK_ARM11 / 1000);
    submit_draws_ = 0;
    submit_splits_ = 0;
    submit_early_ = false;  // C3D_FrameBegin stopped and cleared the GX queue
    flushDeferred();  // the previous frame's GPU work is complete here
    refreshTuning(tuning_.beginFrame());
    gfxSet3D(stereo_half_>0);
    beginEye(false);
    return wait;
}

void Renderer::beginEye(bool right) {
    settings_.stereo_eye=right ? stereo_half_ : -stereo_half_;
    // SetOutput does not remove an existing link under the other eye's index.
    if(target_->side!=(right ? GFX_RIGHT : GFX_LEFT))C3D_RenderTargetDetachOutput(target_);
    C3D_RenderTargetSetOutput(target_,GFX_TOP,right ? GFX_RIGHT : GFX_LEFT,
                             displayTransferFlags(rgb565_,style_.screenDither()));
    const float* fc = scene_ ? scene_->info->fog_color : nullptr;
    u32 clear = fc ? (u32(fc[0] * 255) << 24) | (u32(fc[1] * 255) << 16) | (u32(fc[2] * 255) << 8) | 0xFF : 0x101418FF;
    if (settings_.fog_wall && settings_.fog && scene_) {
        // Exactly the colour fully fogged world draws reach, so the far edge has nothing to show.
        const u32 f = fog_world_ ? packFogColor(fog_world_->color) : fallbackFogColor();
        clear = ((f & 0xFF) << 24) | (((f >> 8) & 0xFF) << 16) | (((f >> 16) & 0xFF) << 8) | 0xFF;
    }
    if(screen_dither_.active()) {
        screen_dither_.begin(clear);
        return;
    }
    if (rgb565_) {  // the fill value is written raw: pack to the 16-bit buffer format
        u32 r = (clear >> 27) & 0x1F, g = (clear >> 18) & 0x3F, b = (clear >> 11) & 0x1F;
        clear = (r << 11) | (g << 5) | b;
    }
    C3D_RenderTargetClear(target_, C3D_CLEAR_ALL, clear, 0);
    C3D_FrameDrawOn(target_);

}

float Renderer::beginRightEye() {
    finishWorld();
    // Queue a left transfer explicitly, then suppress automatic transfer/swap.
    // The right submission swaps the completed pair together. No extra target,
    // command-buffer capacity or per-frame allocation is needed.
    // Early-submit mode may already be consuming the queue. Flush the HUD and
    // effects before appending their final commands and the left-eye transfer.
    flushLinearHeap();
    C3D_FrameSplit(GX_CMDLIST_FLUSH);
    C3D_FrameBufTransfer(&target_->frameBuf,GFX_TOP,GFX_LEFT,target_->transferFlags);
    target_->used=false;
    endFrame();
    const u64 start=svcGetSystemTick();
    C3D_FrameBegin(0); // wait for GPU/left transfer, without a second vsync wait
    textures_.setFrameOpen(true);  // endFrame closed the left eye's frame; this one is open
    const float wait=float(svcGetSystemTick()-start)/float(SYSCLOCK_ARM11/1000);
    submit_draws_=0;submit_splits_=0;submit_early_=false;
    beginEye(true);
    return wait;
}

void Renderer::finishWorld(RenderStats* stats) {
    // UI/dither/fades use screen-space Z, never the world's W-buffer mapping.
    C3D_DepthMap(true,-1.0f,0.0f);
    if(screen_dither_.present(target_,&tone_) && stats) {
        ++stats->draw_calls;stats->triangles+=2;stats->vertices+=4;stats->texture_binds+=3;
    }
}
void Renderer::endFrame() {
    finishWorld();
    if (!submit_early_) {
        C3D_FrameEnd(0);
        textures_.setFrameOpen(false);
        return;
    }
    // The GPU already runs this frame. Flush what the CPU wrote since the first split (UI
    // vertices, effects) where C3D_FrameEnd(0) would, and let the last list flush itself.
    // An idle queue is stopped first, so C3D_FrameEnd queues and starts the rest as usual.
    // A busy queue is only polled and keeps running: C3D_FrameEnd appends the last list and the
    // display transfers behind the split lists (one FIFO), its gxCmdQueueRun is a no-op, and the
    // queue's finish callback swaps the screens; C3D_FrameBegin waits for that as usual.
    // docs/reports/submit-split-early-gpu-20261122.md has the full argument and its limits.
    flushLinearHeap();
    if (gxCmdQueueWait(g_citro3d_queue, 0)) gxCmdQueueStop(g_citro3d_queue);
    C3D_FrameEnd(GX_CMDLIST_FLUSH);
    textures_.setFrameOpen(false);
    submit_early_ = false;
}

bool Renderer::setSubmitSplit(uint32_t draws) {
    const bool available = g_citro3d_queue && !style_.screenDither();
    submit_split_draws_ = available ? draws : 0;
    return available || !draws;
}

void Renderer::splitSubmit() {
    submit_draws_ = 0;
    if (submit_splits_ >= kMaxSubmitSplits || !g_citro3d_queue) return;
    // The GPU reads this frame from now on: flush the CPU's writes first, as C3D_FrameEnd(0) would.
    if (!submit_early_) flushLinearHeap();
    // The split appends commands after that flush, so the command list flushes itself.
    C3D_FrameSplit(GX_CMDLIST_FLUSH);
    if (!submit_early_) {
        // citro3d keeps the queue stopped until C3D_FrameEnd. Once running, it also starts the
        // lists of later splits as they are queued.
        gxCmdQueueRun(g_citro3d_queue);
        submit_early_ = true;
    }
    ++submit_splits_;
}

void Renderer::drawFade(float alpha) {
    if (!fade_quad_ || !(alpha > 0.0f)) return;
    if (alpha > 1.0f) alpha = 1.0f;
    C3D_DepthMap(true,-1.0f,0.0f);
    // The world program with an identity transform (z pushed inside the clip volume) and every
    // attribute but the position fixed: black at `alpha`, unlit. drawScene sets all of this state
    // again next frame.
    C3D_BindProgram(&program_);
    if(loc_world_key_color_>=0)C3D_FVUnifSet(GPU_VERTEX_SHADER,loc_world_key_color_,0,0,0,0);
    if(loc_snap_>=0)C3D_FVUnifSet(GPU_VERTEX_SHADER,loc_snap_,1,1,2,0.5f); // fade has W=1: bypass snapping
    C3D_AttrInfo* attr = C3D_GetAttrInfo();
    AttrInfo_Init(attr);
    AttrInfo_AddLoader(attr, 0, GPU_SHORT, 4);
    for (int a = 1; a <= 5; a++) AttrInfo_AddFixed(attr, a);
    C3D_FixedAttribSet(1, 0, 0, 0, 0);
    C3D_FixedAttribSet(2, 0, 0, 0, alpha * 255.0f);  // colour (the shader scales by 1/255)
    C3D_FixedAttribSet(3, 0, 0, 0, 0);
    C3D_FixedAttribSet(4, 0, 0, 0, 0);
    C3D_FixedAttribSet(5, 0, 0, 0, 0);
    C3D_BufInfo* buf = C3D_GetBufInfo();
    BufInfo_Init(buf);
    BufInfo_Add(buf, fade_quad_, 4 * sizeof(int16_t), 1, 0x0);
    C3D_Mtx m;
    Mtx_Identity(&m);
    m.r[2].z = 0.0f;
    m.r[2].w = -0.5f;
    C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, loc_mvp_, &m);
    C3D_FVUnifSet(GPU_VERTEX_SHADER, loc_uv_, 0.0f, 0.0f, 0.0f, 0.0f);
    for (int c = 0; c < 3; c++) C3D_FVUnifSet(GPU_VERTEX_SHADER, loc_sh_[c], 0.0f, 0.0f, 0.0f, 0.5f);
    C3D_TexEnv* env = C3D_GetTexEnv(0);
    C3D_TexEnvInit(env);
    C3D_TexEnvSrc(env, C3D_Both, GPU_PRIMARY_COLOR, GPU_PRIMARY_COLOR, GPU_PRIMARY_COLOR);
    C3D_TexEnvFunc(env, C3D_Both, GPU_REPLACE);
    for (int i = 1; i < 6; i++) C3D_TexEnvInit(C3D_GetTexEnv(i));
    C3D_DepthTest(true, GPU_ALWAYS, GPU_WRITE_COLOR);  // like the background pass: over everything
    C3D_AlphaTest(false, GPU_ALWAYS, 0);
    C3D_CullFace(GPU_CULL_NONE);
    C3D_FogGasMode(GPU_NO_FOG, GPU_PLAIN_DENSITY, false);
    C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA, GPU_SRC_ALPHA,
                   GPU_ONE_MINUS_SRC_ALPHA);
    C3D_DrawArrays(GPU_TRIANGLE_STRIP, 0, 4);
}

void Renderer::setupAttribs(int vf) {
    C3D_AttrInfo* attr = C3D_GetAttrInfo();
    AttrInfo_Init(attr);
    AttrInfo_AddLoader(attr, 0, GPU_SHORT, 4);          // position (w ignored)
    AttrInfo_AddLoader(attr, 1, GPU_BYTE, 4);           // normal
    AttrInfo_AddLoader(attr, 2, GPU_UNSIGNED_BYTE, 4);  // colour
    AttrInfo_AddLoader(attr, 3, GPU_SHORT, 2);          // texcoord0
    AttrInfo_AddLoader(attr, 4, GPU_SHORT, 2);          // texcoord1
    if (vf == dsf::kVfBlend2) {
        AttrInfo_AddLoader(attr, 5, GPU_SHORT, 2);      // texcoord2
    } else {
        AttrInfo_AddFixed(attr, 5);
        C3D_FixedAttribSet(5, 0, 0, 0, 0);
    }
}

void Renderer::setupTexEnv(int setup) {
    // World unlit gain uses stages 2/3; always clear it when switching to another
    // combiner, especially the skinned-character path after a bright sky draw.
    C3D_TexEnvInit(C3D_GetTexEnv(2));
    C3D_TexEnvInit(C3D_GetTexEnv(3));
    C3D_TexEnv* env = C3D_GetTexEnv(0);
    C3D_TexEnvInit(env);
    if (setup == kEnvLightmap) {
        // (lightmap + ambient) * diffuse * 2
        C3D_TexEnvSrc(env, C3D_RGB, GPU_TEXTURE1, GPU_PRIMARY_COLOR, GPU_TEXTURE0);
        C3D_TexEnvFunc(env, C3D_RGB, GPU_ADD_MULTIPLY);
        C3D_TexEnvSrc(env, C3D_Alpha, GPU_TEXTURE0, GPU_PRIMARY_COLOR, GPU_PRIMARY_COLOR);
        C3D_TexEnvFunc(env, C3D_Alpha, GPU_REPLACE);
        C3D_TexEnvScale(env, C3D_RGB, GPU_TEVSCALE_2);
        C3D_TexEnvInit(C3D_GetTexEnv(1));
    } else if (setup == kEnvBlend2) {
        // stage 0: lerp(diffuse2, diffuse, vertex alpha); stage 1: (lightmap + ambient) * prev * 2
        C3D_TexEnvSrc(env, C3D_RGB, GPU_TEXTURE0, GPU_TEXTURE2, GPU_PRIMARY_COLOR);
        C3D_TexEnvOpRgb(env, GPU_TEVOP_RGB_SRC_COLOR, GPU_TEVOP_RGB_SRC_COLOR, GPU_TEVOP_RGB_SRC_ALPHA);
        C3D_TexEnvFunc(env, C3D_RGB, GPU_INTERPOLATE);
        C3D_TexEnvSrc(env, C3D_Alpha, GPU_TEXTURE0, GPU_PRIMARY_COLOR, GPU_PRIMARY_COLOR);
        C3D_TexEnvFunc(env, C3D_Alpha, GPU_REPLACE);
        C3D_TexEnv* env1 = C3D_GetTexEnv(1);
        C3D_TexEnvInit(env1);
        C3D_TexEnvSrc(env1, C3D_RGB, GPU_TEXTURE1, GPU_PRIMARY_COLOR, GPU_PREVIOUS);
        C3D_TexEnvFunc(env1, C3D_RGB, GPU_ADD_MULTIPLY);
        C3D_TexEnvSrc(env1, C3D_Alpha, GPU_PREVIOUS, GPU_PRIMARY_COLOR, GPU_PRIMARY_COLOR);
        C3D_TexEnvFunc(env1, C3D_Alpha, GPU_REPLACE);
        C3D_TexEnvScale(env1, C3D_RGB, GPU_TEVSCALE_2);
    } else {
        // diffuse * primary * 2 (lit: primary = vcolor * ambient / 2; unlit: primary = vcolor / 2).
        // Unlit (background) materials also take transparency from the vertex alpha.
        C3D_TexEnvSrc(env, C3D_RGB, GPU_TEXTURE0, GPU_PRIMARY_COLOR, GPU_PRIMARY_COLOR);
        C3D_TexEnvFunc(env, C3D_RGB, GPU_MODULATE);
        C3D_TexEnvSrc(env, C3D_Alpha, GPU_TEXTURE0, GPU_PRIMARY_COLOR, GPU_PRIMARY_COLOR);
        C3D_TexEnvFunc(env, C3D_Alpha, setup == kEnvUnlit ? GPU_MODULATE : GPU_REPLACE);
        C3D_TexEnvScale(env, C3D_RGB, GPU_TEVSCALE_2);
        C3D_TexEnvInit(C3D_GetTexEnv(1));
    }
}

void Renderer::drawScene(const Scene& scene, const DrawList& list, const Vec3& eye, float yaw, float pitch,
                         const float sh[3][4], RenderStats* stats) {
    drawScene(scene, list, viewMatrix(eye, yaw, pitch), sh, stats);
}

int Renderer::setFastSubmit(int mode) {
    fast_submit_ = fast_layout_ok_ && mode > 0 ? (mode > 2 ? 2 : mode) : 0;
    fast_stats_ = FastSubmitStats();
    return fast_submit_;
}

void Renderer::drawScene(const Scene& scene, const DrawList& list, const Mat4& view,
                         const float sh[3][4], RenderStats* stats,SceneDrawPass pass) {
    const bool fast = fast_submit_ != 0;
    uint32_t size = 0;
    const uint32_t begin = Citro3dFastDraw::commandOffset(&size);
    // fast_submit=2 also submits the pass through citro3d first (room for both is needed). A pass
    // that hands its commands to the GPU part way (submit_split) cannot be replayed: not compared.
    const bool splits = submit_split_draws_ && pass != SceneDrawPass::Transparent;
    if (fast_submit_ != 2 || splits || begin > size / 2) {
        drawSceneList(scene, list, view, sh, stats, pass, fast);
        fast_stats_.draws += list_draws_;
        fast_stats_.fast_draws += fast_draws_;
        return;
    }
    // Both runs start from the same citro3d state and the same input statistics; the shortcut's
    // words are appended behind citro3d's, compared, then moved down to replace them.
    Citro3dFastDraw::flushPending();
    const uint32_t start = Citro3dFastDraw::commandOffset(&size);
    Citro3dFastDraw::Snapshot* before = Citro3dFastDraw::snapshotStorage(0);
    Citro3dFastDraw::Snapshot* after = Citro3dFastDraw::snapshotStorage(1);
    Citro3dFastDraw::capture(before);
    const RenderStats input = stats ? *stats : RenderStats();
    RenderStats reference = input, shortcut = input;
    drawSceneList(scene, list, view, sh, &reference, pass, false);
    const uint32_t middle = Citro3dFastDraw::commandOffset(&size);
    Citro3dFastDraw::capture(after);
    Citro3dFastDraw::restore(before);
    drawSceneList(scene, list, view, sh, &shortcut, pass, true);
    const uint32_t end = Citro3dFastDraw::commandOffset(&size);
    const int state = Citro3dFastDraw::compareState(after);
    if (state >= 0 && !fast_stats_.state_mismatched_passes++) {
        fast_stats_.first_state_pass = fast_stats_.checked_passes + 1;
        fast_stats_.first_state_offset = uint32_t(state);
    }
    if (stats) *stats = shortcut;
    const uint32_t* words = Citro3dFastDraw::commandWords();
    const uint32_t a = middle - start, b = end - middle, n = a < b ? a : b;
    uint32_t bad = 0;
    while (bad < n && words[start + bad] == words[middle + bad]) ++bad;
    ++fast_stats_.checked_passes;
    fast_stats_.checked_words += b;
    fast_stats_.draws += list_draws_;
    fast_stats_.fast_draws += fast_draws_;
    if ((bad != n || a != b) && !fast_stats_.mismatched_passes++) {
        fast_stats_.first_bad_pass = fast_stats_.checked_passes;
        fast_stats_.first_bad_word = bad;
        fast_stats_.first_bad_value[0] = bad < a ? words[start + bad] : 0;
        fast_stats_.first_bad_value[1] = bad < b ? words[middle + bad] : 0;
        // Draws citro3d wrote before the first difference: walk its commands (GPUCMD_Add layout:
        // first parameter, header with the parameter count - 1 in bits 20-27, the rest, padding).
        uint32_t draws = 0;
        for (uint32_t w = 0; w + 1 < a && w < bad;) {
            const uint32_t header = words[start + w + 1];
            if ((header & 0xFFFF03FFu) == 0x000F022Fu) ++draws;
            const uint32_t params = ((header >> 20) & 0xFF) + 1;
            w += (params + 2) & ~1u;
        }
        fast_stats_.first_bad_draw = draws;
    }
    Citro3dFastDraw::moveCommands(middle, start, b);
}

void Renderer::drawSceneList(const Scene& scene, const DrawList& list, const Mat4& view,
                             const float sh[3][4], RenderStats* stats, SceneDrawPass pass, bool fast) {
    if(pass!=SceneDrawPass::Transparent){last_world_view_=view;last_world_fov_=settings_.fovy_deg;}
    const SceneData& s = scene.data();
    float styled_sh[3][4];
    if(style_.enabled()){styleSh(style_,sh,styled_sh);sh=styled_sh;}
    RenderStats st=pass==SceneDrawPass::Transparent && stats ? *stats : RenderStats();
    C3D_BindProgram(&program_);  // characters switch to the skinned program after this
    if(loc_snap_>=0)C3D_FVUnifSet(GPU_VERTEX_SHADER,loc_snap_,120.0f/style_.snap_pixels,200.0f/style_.snap_pixels,1.0f/255,0.5f);
    C3D_Mtx proj, proj_bg, mvp, vd;
    worldProjection(&proj,settings_,settings_.znear,settings_.zfar);
    worldProjection(&proj_bg,settings_,1.0f,settings_.background_far);
    int cur_pass = -1, cur_env = -1, cur_blend = -1, cur_cull = -1, cur_vf = -1, cur_unlit = -1;
    int cur_vertex_opacity = -1;
    float cur_unlit_gain = -1;
    float cur_rgb_gain=-1;
    int cur_cutoff=-2;
    uint32_t cur_chunk = 0xFFFFFFFF;
    uint32_t cur_light_part=0xFFFFFFFF;
    int cur_world_mode=-1;
    int cur_source_context=-3;
    int cur_part_fog=-2;
    float cur_light[5][4];  // shR/G/B, key direction and colour as uploaded by this call
    bool light_uploaded=false;
    const int light_locations[5]={loc_sh_[0],loc_sh_[1],loc_sh_[2],loc_world_key_dir_,loc_world_key_color_};
    C3D_Tex* cur_tex[3] = {nullptr, nullptr, nullptr};
    bool cur_nearest[3] = {};
    const uint8_t* cur_vbuf = nullptr;
    float cur_uv[3] = {-1, -1, -1};
    const bool split_submit = submit_split_draws_ && pass != SceneDrawPass::Transparent;
    Citro3dFastDraw shortcut;
    fast_draws_ = 0;
    list_draws_ = 0;

    for (int i = 2; i < 6; i++) C3D_TexEnvInit(C3D_GetTexEnv(i));

    for (uint32_t i = 0; i < list.count; i++) {
        const DrawItem& item = list.items[i];
        if(!validSceneDraw(s,item)){++st.invalid_draws;continue;}
        const dsf::Batch& b = s.batches[item.batch];
        const dsf::Material& m = s.materials[b.material];
        const auto tune=material_states_?material_states_[b.material]:renderlab::untunedMaterialState(m);
        if((pass==SceneDrawPass::Opaque && m.pass==dsf::kPassTransparent) ||
           (pass==SceneDrawPass::Transparent && m.pass!=dsf::kPassTransparent))continue;
        const dsf::Chunk& ch = s.chunks[item.chunk];
        const uint8_t* blob = scene.cellBlob(ch.cell, b.lod);
        if (!blob) continue;

        // State below that is not a texture, the vertex buffer or a vertex uniform goes through
        // citro3d, and so does the draw after it (Citro3dFastDraw writes only those three kinds).
        bool through_citro3d = !fast;
        if (m.pass != cur_pass) {
            cur_pass = m.pass;
            if (m.pass == dsf::kPassBackground) {
                // Same source FogBank, but a LUT for background projection near=1/far=background_far.
                C3D_DepthMap(!settings_.distance_fog,-1.0f,0.0f);
                C3D_DepthTest(true, GPU_ALWAYS, GPU_WRITE_COLOR);
                C3D_FogGasMode(GPU_NO_FOG, GPU_PLAIN_DENSITY, false);
            } else {
                C3D_DepthMap(settings_.fog_depth==FogDepthMode::Perspective,
                              fogDepthScale(settings_.fog_depth,settings_.znear),0.0f);
                C3D_DepthTest(true, GPU_GREATER, m.pass == dsf::kPassTransparent ? GPU_WRITE_COLOR : GPU_WRITE_ALL);
                if (settings_.fog
#if DS_RENDER_DIAGNOSTICS
                    && !debug_.no_fog
#endif
                ) {
                    C3D_FogGasMode(GPU_FOG, GPU_PLAIN_DENSITY, false);
                    if (fog_world_) {
                        bindFog(fog_world_, &fog_world_lut_, &fog_world_rev_, &fog_world_built_, true);
                    } else {
                        C3D_FogColor(fallbackFogColor());
                        C3D_FogLutBind(&fog_lut_);
                        fog_color_overridden_ = false;
                    }
                } else {
                    C3D_FogGasMode(GPU_NO_FOG, GPU_PLAIN_DENSITY, false);
                }
            }
            cur_chunk = 0xFFFFFFFF;  // projection changes between passes
            cur_part_fog=-2;
            st.state_changes++;
            through_citro3d = true;
        }
        // A map piece's FogBank is not the player's character fog. LUTs were
        // prepared once at binding; switching a visible part does no allocation
        // or LUT rebuilding. Missing optional records retain the old path.
        const auto* world_zone=world_zones_ && world_lighting_enabled_ && world_lighting_->enabled() && ch.part<s.part_count
            ? world_zones_[ch.part] : nullptr;
        // The fog wall needs one colour on screen: every piece takes the player's zone fog.
        int part_fog=!settings_.fog_wall && world_zone && world_zone->world_fog<world_fog_count_ &&
            world_fogs_[world_zone->world_fog].active ? int(world_zone->world_fog) : -1;
        if((m.pass!=dsf::kPassBackground || settings_.distance_fog) && part_fog!=cur_part_fog && settings_.fog
#if DS_RENDER_DIAGNOSTICS
           && !debug_.no_fog
#endif
        ) {
            if(part_fog>=0) {
                C3D_FogGasMode(GPU_FOG,GPU_PLAIN_DENSITY,false);
                C3D_FogLutBind(m.pass==dsf::kPassBackground?&world_fogs_[part_fog].background_lut:&world_fogs_[part_fog].lut);
                C3D_FogColor(world_fogs_[part_fog].color);
                fog_color_overridden_=true;
            } else if(m.pass==dsf::kPassBackground) {
                C3D_FogGasMode(GPU_NO_FOG,GPU_PLAIN_DENSITY,false); // source has no atmosphere binding
            } else if(fog_world_) {
                bindFog(fog_world_,&fog_world_lut_,&fog_world_rev_,&fog_world_built_,true);
            } else {
                C3D_FogLutBind(&fog_lut_);
                C3D_FogColor(fallbackFogColor());
                fog_color_overridden_=false;
            }
            cur_part_fog=part_fog;++st.state_changes;
            through_citro3d = true;
        }
        int env = envSetupFor(m.type);
        if(!tune.lightmaps&&(env==kEnvLightmap||env==kEnvBlend2))env=kEnvDiffuse;
#if DS_RENDER_DIAGNOSTICS
        if(debug_.no_lightmap && (env==kEnvLightmap || env==kEnvBlend2))env=kEnvDiffuse;
        if(debug_.mode==RenderDebugMode::Unlit)env=kEnvDiffuse;
#endif
        if (env != cur_env) {
            setupTexEnv(env);
            cur_env = env;
            cur_vertex_opacity = -1;
            cur_unlit_gain = -1;
            st.state_changes++;
            through_citro3d = true;
        }
        const int vertex_opacity = worldVertexOpacity(m.type, m.blend);
        if (vertex_opacity != cur_vertex_opacity) {
            C3D_TexEnvFunc(C3D_GetTexEnv(0), C3D_Alpha, vertex_opacity ? GPU_MODULATE : GPU_REPLACE);
            cur_vertex_opacity = vertex_opacity;
            ++st.state_changes;
            through_citro3d = true;
        }
        float unlit_gain = m.type == dsf::kMatUnlit ? m.lightmap_scale : 1.0f;
#if DS_RENDER_DIAGNOSTICS
        if(debug_.mode != RenderDebugMode::Normal) unlit_gain = 1.0f;
#endif
        if(unlit_gain != cur_unlit_gain) {
            cur_unlit_gain = unlit_gain;
            for(int stage=2;stage<=3;++stage)C3D_TexEnvInit(C3D_GetTexEnv(stage));
            if(unlit_gain != 1.0f) {
                const auto gain=unlitGainStages(unlit_gain);
                auto* first=C3D_GetTexEnv(2);
                C3D_TexEnvSrc(first,C3D_RGB,GPU_PREVIOUS,GPU_CONSTANT,GPU_PREVIOUS);
                C3D_TexEnvFunc(first,C3D_RGB,GPU_MODULATE);
                C3D_TexEnvColor(first,0xff000000u|uint32_t(gain.factor)*0x010101u);
                C3D_TexEnvScale(first,C3D_RGB,GPU_TEVSCALE_4);
                auto* second=C3D_GetTexEnv(3);
                C3D_TexEnvScale(second,C3D_RGB,gain.scale16 ? GPU_TEVSCALE_4 : GPU_TEVSCALE_2);
            }
            ++st.state_changes;
            through_citro3d = true;
        }
        if(cur_rgb_gain!=tune.gain){bindRgbGain(tune.gain);cur_rgb_gain=tune.gain;++st.state_changes;through_citro3d=true;}
        if (m.blend != cur_blend || cur_cutoff!=tune.cutoff) {
            cur_blend = m.blend;
            cur_cutoff=tune.cutoff;
            C3D_AlphaTest(m.blend == dsf::kBlendAlphaTest, GPU_GREATER, tune.cutoff);
            if (m.blend == dsf::kBlendAlpha)
                C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA, GPU_SRC_ALPHA,
                               GPU_ONE_MINUS_SRC_ALPHA);
            else if (m.blend == dsf::kBlendAdd)
                C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_SRC_ALPHA, GPU_ONE, GPU_SRC_ALPHA, GPU_ONE);
            else
                C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, GPU_ZERO, GPU_ONE, GPU_ZERO);
            st.state_changes++;
            through_citro3d = true;
        }
        if (int(tune.two_sided) != cur_cull) {
            cur_cull = int(tune.two_sided);
            C3D_CullFace((tune.two_sided
#if DS_RENDER_DIAGNOSTICS
                         || debug_.no_cull
#endif
                        ) ? GPU_CULL_NONE : GPU_CULL_BACK_CCW);
            st.state_changes++;
            through_citro3d = true;
        }
        int unlit = m.type == dsf::kMatUnlit ? 1 : 0;
#if DS_RENDER_DIAGNOSTICS
        if(debug_.mode==RenderDebugMode::Unlit)unlit=1;
        if(debug_.mode==RenderDebugMode::MaterialIds || debug_.mode==RenderDebugMode::DrawGroups) {
            uint32_t id=b.material;
            if(debug_.mode==RenderDebugMode::DrawGroups) {
                id=0;for(int g=0;g<4;++g)id=(id*16777619u)^ch.draw_groups[g];
            }
            auto* e=C3D_GetTexEnv(0);C3D_TexEnvSrc(e,C3D_RGB,GPU_CONSTANT,GPU_CONSTANT,GPU_CONSTANT);
            C3D_TexEnvColor(e,renderDebugColor(id));C3D_TexEnvFunc(e,C3D_RGB,GPU_REPLACE);
            C3D_TexEnvScale(e,C3D_RGB,GPU_TEVSCALE_1);
            // Disable later RGB lighting stages, preserving their alpha behavior.
            for(int stage=1;stage<6;++stage) {
                auto* later=C3D_GetTexEnv(stage);C3D_TexEnvSrc(later,C3D_RGB,GPU_PREVIOUS,GPU_PREVIOUS,GPU_PREVIOUS);
                C3D_TexEnvFunc(later,C3D_RGB,GPU_REPLACE);C3D_TexEnvScale(later,C3D_RGB,GPU_TEVSCALE_1);
            }
            through_citro3d = true;
        }
#endif
        if (b.vertex_format != cur_vf) {
            setupAttribs(b.vertex_format);
            cur_vf = b.vertex_format;
            cur_vbuf = nullptr;
            through_citro3d = true;
        }
        // Lightmapped surfaces retain baked direct illumination. For surfaces
        // without lightmaps, recover the MSB part's source LightBank instead of
        // lighting the entire scene with only the player's EnvDif cube.
        const int context=scene.chunkContext(item.chunk,list.display_groups,list.use_draw_groups);
        const float (*source_sh)[4]=context>=0 ? s.envs[s.contexts[context].env].sh : sh;
        const bool source_world=m.type==dsf::kMatLit && world_zone && world_lighting_ && !unlit;
        uint32_t light_changed = 0;  // vectors of cur_light to upload before this draw
        if (unlit != cur_unlit || ch.part!=cur_light_part || int(source_world)!=cur_world_mode || context!=cur_source_context) {
            cur_source_context=context;
            cur_unlit = unlit;
            cur_light_part=ch.part;
            cur_world_mode=int(source_world);
            lighting::CharacterLight light;
            const bool use_source=source_world && world_lighting_->worldLight(world_zone,source_sh,&light);
            const float gain=tuning_.active().get(renderlab::Param::WorldLight);
            const float key_gain=tuning_.active().get(renderlab::Param::KeyLight);
            float next[5][4];
            for (int c = 0; c < 3; c++) {
                const float* source=use_source?light.sh[c]:source_sh[c];
                for(int k=0;k<4;++k)next[c][k]=unlit ? (k==3 ? 0.5f : 0.0f) : (gain==1 ? source[k] : source[k]*gain);
            }
            for(int k=0;k<3;++k){
                next[3][k]=use_source?light.key_dir[k]:0;
                next[4][k]=use_source?light.key_color[k]*key_gain:0;
            }
            next[3][3]=next[4][3]=0;
            // Most parts share their light. Each dirty uniform also sends citro3d through its
            // 96-flag scan on the next draw, so upload only the vectors whose bits changed.
            for(int u=0;u<5;++u){
                if(light_locations[u]<0 || (light_uploaded && !memcmp(next[u],cur_light[u],sizeof(next[u]))))continue;
                memcpy(cur_light[u],next[u],sizeof(next[u]));
                light_changed|=1u<<u;
            }
            light_uploaded=true;
        }
        // Textures. Units the combiner does not read get an 8x8 dummy (cheap to sample, stays in the
        // texture cache); citro3d cannot unbind units 1/2 (NULL crashes inside C3D_TexBind).
        C3D_Tex* bind[3] = {nullptr, nullptr, nullptr};
        for (int u = 0; u < 3; u++) {
            bool used = m.tex[u] != dsf::kNoTexture && (u == 0 || env == kEnvLightmap || env == kEnvBlend2) &&
                        (u != 2 || env == kEnvBlend2);
            C3D_Tex* t = used ? textures_.get(m.tex[u]) : textures_.dummy();
            const bool source_nearest=style_.enabled() && style_.nearest && used && u!=1 && m.blend!=dsf::kBlendAlpha;
            const bool nearest=used && (tune.inherit_filter?source_nearest:tune.nearest);
            if (t != cur_tex[u] || nearest!=cur_nearest[u]) {
                C3D_TexSetFilter(t,nearest ? GPU_NEAREST : GPU_LINEAR,nearest ? GPU_NEAREST : GPU_LINEAR);
                cur_nearest[u]=nearest;
                bind[u] = t;
                cur_tex[u] = t;
                st.texture_binds++;
                if (!through_citro3d && !Citro3dFastDraw::plainTexture(t)) through_citro3d = true;
            }
        }
        bool matrix = false;
        if (item.chunk != cur_chunk) {
            cur_chunk = item.chunk;
            toC3D(view * dequantMatrix(ch.dq_scale, ch.dq_offset), &vd);
            Mtx_Multiply(&mvp, m.pass == dsf::kPassBackground ? &proj_bg : &proj, &vd);
            matrix = true;
            st.matrix_uploads++;
        }
        bool uv = false;
        if (b.uv_scale[0] != cur_uv[0] || b.uv_scale[1] != cur_uv[1] || b.uv_scale[2] != cur_uv[2]) {
            memcpy(cur_uv, b.uv_scale, sizeof(cur_uv));
            uv = true;
        }
        // Batches of one chunk share a vertex group (converter): reconfigure the buffer only on change.
        const uint8_t* vbuf = blob + b.vertex_offset;
        const bool buffer = vbuf != cur_vbuf;
        if (buffer) {
            cur_vbuf = vbuf;
            st.buffer_setups++;
            st.vertices += b.vertex_count;  // vertices in the bound group (counted once per setup)
        }
        const int attributes = b.vertex_format == dsf::kVfBlend2 ? 6 : 5;
        const uint64_t permutation = b.vertex_format == dsf::kVfBlend2 ? 0x543210 : 0x43210;
        const uint8_t* indices = blob + b.index_offset;
        uint32_t indices_pa = 0;
        if (!through_citro3d) {
            // Below the attribute buffer base citro3d would skip the draw (or the buffer): leave it to citro3d.
            indices_pa = Citro3dFastDraw::physical(indices);
            through_citro3d = indices_pa < Citro3dFastDraw::kBufferBase || !shortcut.hasRoom() ||
                              (buffer && Citro3dFastDraw::physical(vbuf) < Citro3dFastDraw::kBufferBase);
        }
        if (through_citro3d) {
            for (int u = 0; u < 5; u++)
                if (light_changed & (1u << u))
                    C3D_FVUnifSet(GPU_VERTEX_SHADER, light_locations[u], cur_light[u][0], cur_light[u][1], cur_light[u][2],
                                  cur_light[u][3]);
            for (int u = 0; u < 3; u++)
                if (bind[u]) C3D_TexBind(u, bind[u]);
            if (matrix) C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, loc_mvp_, &mvp);
            if (uv) C3D_FVUnifSet(GPU_VERTEX_SHADER, loc_uv_, b.uv_scale[0], b.uv_scale[1], b.uv_scale[2], 0.0f);
            if (buffer) {
                C3D_BufInfo* buf = C3D_GetBufInfo();
                BufInfo_Init(buf);
                BufInfo_Add(buf, vbuf, dsf::kVertexStride[b.vertex_format], attributes, permutation);
            }
            C3D_DrawElements(GPU_TRIANGLES, int(b.index_count), C3D_UNSIGNED_SHORT, indices);
        } else {
            for (int u = 0; u < 5; u++)
                if (light_changed & (1u << u))
                    shortcut.vec(light_locations[u], cur_light[u][0], cur_light[u][1], cur_light[u][2], cur_light[u][3]);
            for (int u = 0; u < 3; u++)
                if (bind[u]) shortcut.texture(u, bind[u]);
            if (matrix) shortcut.mtx4x4(loc_mvp_, mvp);
            if (uv) shortcut.vec(loc_uv_, b.uv_scale[0], b.uv_scale[1], b.uv_scale[2], 0.0f);
            if (buffer) shortcut.buffer(vbuf, dsf::kVertexStride[b.vertex_format], uint32_t(attributes), permutation);
            shortcut.drawTriangles(b.index_count, indices_pa);
            ++fast_draws_;
        }
        st.draw_calls++;
        ++list_draws_;
        st.triangles += b.index_count / 3;
        if (split_submit && ++submit_draws_ >= submit_split_draws_) splitSubmit();
    }
    // Leave a neutral state for anything drawn afterwards.
    C3D_AlphaTest(false, GPU_ALWAYS, 0);
    C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, GPU_ZERO, GPU_ONE, GPU_ZERO);
    if (stats) *stats = st;
}

void Renderer::geometryEvent(ResourceOp op,uint32_t cell,int lod,void* p,uint32_t size) {
    if(op==ResourceOp::Request)allocation_trace_.request(cell,lod);
    if(op==ResourceOp::Allocated){allocation_trace_.allocated(cell,lod,allocation_frame_);allocation_wait_trace_.allocated(cell,lod,allocation_frame_);}
    if(op==ResourceOp::Ready){allocation_trace_.ready(cell,lod,allocation_frame_);allocation_wait_trace_.ready(cell,lod,allocation_frame_);}
    if(op==ResourceOp::CapacitySkipped){++capacity_skips_;allocation_wait_trace_.cancel(cell,lod,allocation_frame_,1);}
    if(op==ResourceOp::Cancelled)allocation_wait_trace_.cancel(cell,lod,allocation_frame_,2,true);
    if(op==ResourceOp::ScopeClosed)allocation_wait_trace_.closeScope(allocation_frame_);
    if(op==ResourceOp::Deferred || op==ResourceOp::CapacityPressure){
        const auto heap=mallinfo();const auto memory=observeLinearMemory();
        GeometryAllocationFailure wait{allocation_wait_trace_.count()+allocation_wait_trace_.overwritten()+1,allocation_frame_,size,
            linearSpaceFree(),uint32_t(heap.uordblks),uint32_t(heap.fordblks),geometry_bytes_,deferred_count_};
        wait.largest=memory.largest;wait.complete=memory.complete;
        allocation_wait_trace_.request(cell,lod);allocation_wait_trace_.push(wait,op==ResourceOp::Deferred?1:2);
    }
    ResourceEvent e;e.op=op;e.id=cell;e.lod=int8_t(lod);e.address=reinterpret_cast<uintptr_t>(p);
    e.size=p ? uint32_t(linearGetSize(p)) : size;e.frame=allocation_frame_;
    e.tick=svcGetSystemTick();e.linear_free=linearSpaceFree();resource_trace_.record(e);
}

void* Renderer::allocGeometry(uint32_t size) {
    void* p = linearMemAlign(size, 16);
    if (!p) {
        alloc_failures_++;
        const auto heap=mallinfo();
        const auto memory=observeLinearMemory();
        GeometryAllocationFailure failure{alloc_failures_,allocation_frame_,size,linearSpaceFree(),
            uint32_t(heap.uordblks),uint32_t(heap.fordblks),geometry_bytes_,deferred_count_};
        failure.largest=memory.largest;failure.complete=memory.complete;allocation_trace_.push(failure);
        return nullptr;
    }
    geometry_bytes_ += linearGetSize(p);
    return p;
}

void Renderer::freeGeometry(void* p) {
    if (!p) return;
    geometry_bytes_ -= linearGetSize(p);
    if (deferred_count_ < deferred_capacity_) deferred_geometry_[deferred_count_++] = p;
    else {
        const auto address=reinterpret_cast<uintptr_t>(p);const uint32_t size=linearGetSize(p);
        linearFree(p);ResourceEvent e;e.op=ResourceOp::Released;e.address=address;e.size=size;
        e.frame=allocation_frame_;e.tick=svcGetSystemTick();e.linear_free=linearSpaceFree();resource_trace_.record(e);
    } // capacity exceeds both resident LOD slots plus pending jobs
}

void Renderer::geometryWritten(void* p, uint32_t size) { GSPGPU_FlushDataCache(p, size); }

// ------------------------------------------------------------------------------------------------
// Characters

bool Renderer::loadCharacter(const CharacterData& c, const char* dir, CharacterGpu* out,
                             const CharacterGpu* texture_donor, const char* donor_dir) {
    *out = CharacterGpu();
    if(!c.vdat || !c.vdat_size)return false; // CPU upload data may already have been released
    out->data = &c;
    out->vdat = static_cast<uint8_t*>(linearMemAlign(c.vdat_size, 16));
    out->textures = static_cast<C3D_Tex*>(calloc(c.texture_count ? c.texture_count : 1, sizeof(C3D_Tex)));
    out->tex_ok = static_cast<uint8_t*>(calloc(c.texture_count ? c.texture_count : 1, 1));
    const bool tuning_ready=renderlab::validAsset(tuning_.preset().asset);
    if(tuning_ready)out->material_ids=static_cast<uint64_t*>(malloc(sizeof(uint64_t)*(c.material_count?c.material_count:1)));
    if (!out->vdat || !out->textures || !out->tex_ok || (tuning_ready&&!out->material_ids)) {
        freeCharacter(out);
        return false;
    }
    for(uint32_t i=0;out->material_ids&&i<c.material_count;++i)out->material_ids[i]=renderlab::materialKey(c.info->model,c.materials[i],c.textures,c.texture_count);
    memcpy(out->vdat, c.vdat, c.vdat_size);
    GSPGPU_FlushDataCache(out->vdat, c.vdat_size);
    out->gpu_bytes = c.vdat_size;
    for (uint32_t i = 0; i < c.texture_count; i++) {
        char path[256];
        snprintf(path, sizeof(path), "%s/%s.t3x", dir, c.textures[i].file);
        if (texture_donor && texture_donor->data && texture_donor->tex_ok && donor_dir) {
            const CharacterData& d = *texture_donor->data;
            bool shared = false;
            for (uint32_t j = 0; j < d.texture_count && !shared; j++) {
                if (texture_donor->tex_ok[j] != 1 || memcmp(&d.textures[j], &c.textures[i], sizeof(c.textures[i]))) continue;
                char donor_path[256];
                snprintf(donor_path, sizeof(donor_path), "%s/%s.t3x", donor_dir, d.textures[j].file);
                if (!sameFileContents(path, donor_path)) continue;
                out->textures[i] = texture_donor->textures[j];
                out->tex_ok[i] = 2;
                shared = true;
            }
            if (shared) continue;
        }
        FILE* f=fopen(path,"rb"); // Original character texture, independent of world palette.
        if (!f) continue;
        const bool vram = textures_.characterFitsVram(c.textures[i].gpu_bytes);
        Tex3DS_Texture t3x = Tex3DS_TextureImportStdio(f, &out->textures[i], nullptr, vram);
        if (!t3x && vram && !fseek(f, 0, SEEK_SET))
            t3x = Tex3DS_TextureImportStdio(f, &out->textures[i], nullptr, false);
        fclose(f);
        if (!t3x) continue;
        Tex3DS_TextureFree(t3x);
        C3D_TexSetFilter(&out->textures[i], GPU_LINEAR, GPU_LINEAR);
        if (c.textures[i].mip_levels > 1)
            C3D_TexSetFilterMipmap(&out->textures[i], textures_.trilinear() ? GPU_LINEAR : GPU_NEAREST);
        C3D_TexSetWrap(&out->textures[i], GPU_REPEAT, GPU_REPEAT);
        out->tex_ok[i] = 1;
        out->gpu_bytes += c.textures[i].gpu_bytes;
    }
    return true;
}

void Renderer::freeCharacter(CharacterGpu* g) {
    if (g->textures && g->data) {
        for (uint32_t i = 0; i < g->data->texture_count; i++)
            if (g->tex_ok && g->tex_ok[i] == 1) C3D_TexDelete(&g->textures[i]);
    }
    free(g->textures);
    free(g->tex_ok);
    free(g->material_ids);
    if (g->vdat) linearFree(g->vdat);
    *g = CharacterGpu();
}

void Renderer::drawCharacter(const CharacterGpu& g, const Mat34* skin, const Vec3& pos, float yaw, const Vec3& eye,
                             float cam_yaw, float cam_pitch, const float sh[3][4], CharacterDisplayMask disp_mask,
                             RenderStats* stats) {
    drawCharacter(g, skin, pos, yaw, eye, viewMatrix(eye, cam_yaw, cam_pitch), sh, disp_mask, stats);
}

void Renderer::drawCharacter(const CharacterGpu& g, const Mat34* skin, const Vec3& pos, float yaw, const Vec3& eye,
                             const Mat4& view, const float sh[3][4], CharacterDisplayMask disp_mask, RenderStats* stats) {
    float cy = std::cos(yaw), sy = std::sin(yaw);
    Mat34 world = {{{cy, 0, sy, pos.x}, {0, 1, 0, pos.y}, {-sy, 0, cy, pos.z}}};
    drawCharacter(g, skin, world, eye, view, sh, disp_mask, stats);
}

void Renderer::drawCharacter(const CharacterGpu& g, const Mat34* skin, const Mat34& world3, const Vec3& eye,
                             float cam_yaw, float cam_pitch, const float sh[3][4], CharacterDisplayMask disp_mask,
                             RenderStats* stats) {
    drawCharacter(g, skin, world3, eye, viewMatrix(eye, cam_yaw, cam_pitch), sh, disp_mask, stats);
}

void Renderer::drawCharacter(const CharacterGpu& g, const Mat34* skin, const Mat34& world3, const Vec3& eye,
                             const Mat4& view, const float sh[3][4], CharacterDisplayMask disp_mask, RenderStats* stats) {
    const CharacterData& c = *g.data;
    C3D_BindProgram(&skin_program_);
    C3D_AttrInfo* attr = C3D_GetAttrInfo();
    AttrInfo_Init(attr);
    AttrInfo_AddLoader(attr, 0, GPU_SHORT, 4);          // position
    AttrInfo_AddLoader(attr, 1, GPU_BYTE, 4);           // normal
    AttrInfo_AddLoader(attr, 2, GPU_UNSIGNED_BYTE, 4);  // bone slots * 3
    AttrInfo_AddLoader(attr, 3, GPU_UNSIGNED_BYTE, 4);  // weights
    AttrInfo_AddLoader(attr, 4, GPU_SHORT, 2);          // texcoord0
    setupTexEnv(kEnvDiffuse);
    C3D_DepthMap(settings_.fog_depth==FogDepthMode::Perspective,
                  fogDepthScale(settings_.fog_depth,settings_.znear),0.0f);
    C3D_DepthTest(true, GPU_GREATER, GPU_WRITE_ALL);
    C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, GPU_ZERO, GPU_ONE, GPU_ZERO);
    if (settings_.fog
#if DS_RENDER_DIAGNOSTICS
        && !debug_.no_fog
#endif
    ) {
        C3D_FogGasMode(GPU_FOG, GPU_PLAIN_DENSITY, false);
        if (fog_chars_) {
            bindFog(fog_chars_, &fog_chars_lut_, &fog_chars_rev_, &fog_chars_built_, true);
        } else {
            if (fog_color_overridden_ && scene_) {  // an override's colour is still set: back to drawScene's
                C3D_FogColor(fallbackFogColor());
                fog_color_overridden_ = false;
            }
            C3D_FogLutBind(&fog_lut_);
        }
    } else C3D_FogGasMode(GPU_NO_FOG,GPU_PLAIN_DENSITY,false);
    C3D_TexBind(1, textures_.dummy());
    C3D_TexBind(2, textures_.dummy());

    // MVP = projection * view * world (translate * rotate * uniform scale)
    Mat4 world = Mat4::identity();
    for (int r = 0; r < 3; r++)
        for (int col = 0; col < 4; col++) world.m[r][col] = world3.m[r][col];
    C3D_Mtx proj, vw, mvp;
    worldProjection(&proj,settings_,settings_.znear,settings_.zfar);
    toC3D(view * world, &vw);
    Mtx_Multiply(&mvp, &proj, &vw);
    C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, sk_mvp_, &mvp);
    // Ambient SH evaluated with model-space normals: rotate the linear term by R^T (R = rotation
    // part of the world matrix with the uniform scale removed).
    float sc = std::sqrt(world3.m[0][0] * world3.m[0][0] + world3.m[1][0] * world3.m[1][0] + world3.m[2][0] * world3.m[2][0]);
    float inv_s = sc > 1e-6f ? 1.0f / sc : 1.0f;
    float model_sh[3][4];
    for (int k = 0; k < 3; k++) {
        for (int j = 0; j < 3; j++)
            model_sh[k][j] = (world3.m[0][j] * sh[k][0] + world3.m[1][j] * sh[k][1] + world3.m[2][j] * sh[k][2]) * inv_s;
        model_sh[k][3]=sh[k][3];
    }
    // Key light (setCharacterKeyLight): direction into model space like the SH, in uvScale.yzw; colour 0
    // without one, which leaves the shader's SH result unchanged.
    const bool key = has_key_ && sk_key_ >= 0;
    float kd[3] = {0, 0, 0};
    if (key)
        for (int j = 0; j < 3; j++)
            kd[j] = (world3.m[0][j] * key_dir_[0] + world3.m[1][j] * key_dir_[1] + world3.m[2][j] * key_dir_[2]) * inv_s;
    const float* dqs = c.info->dq_scale;
    const float* dqo = c.info->dq_offset;
    C3D_FVUnifSet(GPU_VERTEX_SHADER, sk_dqs_, dqs[0], dqs[1], dqs[2], 0.0f);
    C3D_FVUnifSet(GPU_VERTEX_SHADER, sk_dqo_, dqo[0], dqo[1], dqo[2], 0.0f);

    int cur_mat = -1;
    float cur_gain=-1;
    for (uint32_t bi = 0; bi < c.batch_count; bi++) {
        const dsf::SkinBatch& b = c.batches[bi];
        uint16_t part = c.materials[b.material].reserved;  // 1 + display-mask bit, 0 = always
        if (!characterPartVisible(part, disp_mask)) continue;
        if (int(b.material) != cur_mat) {
            const dsf::Material& m = c.materials[b.material];
            const auto values=tuning_.material(g.material_ids?g.material_ids[b.material]:0);
            const auto tune=renderlab::materialState(m,values);
            bindRgbGain(tune.gain);
            // Reuse the existing SH/key uniforms: apply the source material factor before the
            // VSH clamps irradiance. No new texture, vertex attribute, shader instruction or draw.
            // Legacy DSA materials carry 1.0. Upload only when the scalar changes.
            if(m.lightmap_scale!=cur_gain) {
                cur_gain=m.lightmap_scale;
                auto light=characterMaterialLight(model_sh,key ? key_color_ : nullptr,cur_gain);
                const float sh_gain=tuning_.active().get(renderlab::Param::CharacterLight),key_gain=tuning_.active().get(renderlab::Param::KeyLight);
                if(sh_gain!=1)for(auto& channel:light.sh)for(float& value:channel)value*=sh_gain;
                if(key_gain!=1)for(float& value:light.key)value*=key_gain;
                for(int k=0;k<3;++k)C3D_FVUnifSet(GPU_VERTEX_SHADER,sk_sh_[k],
                    light.sh[k][0],light.sh[k][1],light.sh[k][2],light.sh[k][3]);
                if(sk_key_>=0)C3D_FVUnifSet(GPU_VERTEX_SHADER,sk_key_,light.key[0],light.key[1],light.key[2],0);
            }
            auto* tex=g.tex_ok[m.tex[0]] ? &g.textures[m.tex[0]] : textures_.dummy();
            C3D_TexSetFilter(tex,tune.nearest?GPU_NEAREST:GPU_LINEAR,tune.nearest?GPU_NEAREST:GPU_LINEAR);
            C3D_TexBind(0,tex);
            C3D_AlphaTest(m.blend == dsf::kBlendAlphaTest, GPU_GREATER, tune.cutoff);
            C3D_CullFace(tune.two_sided ? GPU_CULL_NONE : GPU_CULL_BACK_CCW);
            cur_mat = int(b.material);
        }
        C3D_FVec* rows = C3D_FVUnifWritePtr(GPU_VERTEX_SHADER, sk_bones_, int(b.palette_count) * 3);
        for (uint32_t k = 0; k < b.palette_count; k++) {
            const Mat34& sm = skin[b.palette[k]];
            for (int r = 0; r < 3; r++) {
                C3D_FVec& v = rows[k * 3 + uint32_t(r)];
                v.x = sm.m[r][0];
                v.y = sm.m[r][1];
                v.z = sm.m[r][2];
                v.w = sm.m[r][3];
            }
        }
        if (key) C3D_FVUnifSet(GPU_VERTEX_SHADER, sk_uv_, b.uv_scale, kd[0], kd[1], kd[2]);
        else C3D_FVUnifSet(GPU_VERTEX_SHADER, sk_uv_, b.uv_scale, b.uv_scale, 0.0f, 0.0f);
        C3D_BufInfo* buf = C3D_GetBufInfo();
        BufInfo_Init(buf);
        BufInfo_Add(buf, g.vdat + b.vertex_offset, dsf::kSkinnedStride, 5, 0x43210);
        C3D_DrawElements(GPU_TRIANGLES, int(b.index_count), C3D_UNSIGNED_SHORT, g.vdat + b.index_offset);
        if (stats) {
            stats->draw_calls++;
            stats->char_draws++;
            stats->triangles += b.index_count / 3;
            stats->char_triangles += b.index_count / 3;
        }
    }
    C3D_AlphaTest(false, GPU_ALWAYS, 0);
}

}  // namespace ds
