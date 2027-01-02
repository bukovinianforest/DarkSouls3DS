#include "renderer.h"
#include "character_lod.h"
#include "character_material.h"
#include "chunk_view.h"
#include "clip_plane.h"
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
#include "citro3d_fast_draw_3ds.h"
#include "citro3d_queue_3ds.h"

extern "C" {
extern u32 __ctru_linear_heap, __ctru_linear_heap_size;
}

namespace ds {

gxCmdQueue_s* g_citro3d_queue = nullptr;

namespace {
// Alpha-test reference for kBlendAlphaTest materials, world and characters alike.
constexpr int kAlphaCutoff = 127;
constexpr float kRefreshMs = 17.0f;  // one refresh of the screens, rounded up

// The flush C3D_FrameEnd(0) performs before the GPU reads a frame: the whole linear heap.
void flushLinearHeap() {
    GSPGPU_FlushDataCache(reinterpret_cast<const void*>(uintptr_t(__ctru_linear_heap)), __ctru_linear_heap_size);
}

constexpr u32 displayTransferFlags(bool rgb565) {
    return GX_TRANSFER_FLIP_VERT(0) | GX_TRANSFER_OUT_TILED(0) | GX_TRANSFER_RAW_COPY(0) |
           GX_TRANSFER_IN_FORMAT(rgb565 ? GX_TRANSFER_FMT_RGB565 : GX_TRANSFER_FMT_RGBA8) |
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

// Turns the user clipping plane on. citro3d never writes its registers (0x47-0x4B), so neither its context nor the
// shortcut's copy of it knows of them: they go straight into the command buffer, in order with the draws round them.
// The GPU keeps the points whose clip position c has dot(plane, c) >= 0.
void beginClip(const float plane[4]) {
    u32 words[5] = {1};  // enable, then the coefficients of x, y, z, w
    for (int i = 0; i < 4; i++) words[1 + i] = f32tof24(plane[i]);
    GPUCMD_AddIncrementalWrites(GPUREG_FRAGOP_CLIP, words, 5);
}
void endClip() { GPUCMD_AddWrite(GPUREG_FRAGOP_CLIP, 0); }

}  // namespace

bool Renderer::setDiagnostics(const RenderDebugSettings& settings) {
#if DS_RENDER_DIAGNOSTICS
    if(unsigned(settings.mode)>unsigned(RenderDebugMode::DrawGroups))return false;
    debug_=settings;return true;
#else
    (void)settings;return false;
#endif
}

bool Renderer::init(bool rgb565, bool source_tone, const picascale::UpscaleConfig* upscale) {
    rgb565_ = rgb565;
    // The restored source Burg roster reached1386 draws/25 visible characters
    // and exhausted512 KiB in native GPUCMD_AddInternal. Reserve1 MiB for the
    // same complete draw list; the existing streaming budget accounts for this
    // additional linear owner. Never drop required actors or draws to fit it.
    if (!C3D_Init(C3D_DEFAULT_CMDBUF_SIZE * 4)) return false;
    c3d_ready_ = true;
    fast_layout_ok_ = Citro3dFastDraw::verifyLayout();
    if(source_tone && !screen_dither_.init())return false;
    tone_pass_ = screen_dither_.active();
    // Before the display target: PicaScale may need the offscreen target without the source tone.
    // A disabled configuration is kept too: the System menu turns it on with the configured scale.
    ps_tel_ = picascale::Telemetry();
    ps_pending_set_ = false;
    if (upscale) { ps_cfg_ = *upscale; picascale::sanitize(&ps_cfg_); }
    if (upscale && upscale->enabled()) setupPicaScale(*upscale);
    screen_image_.init();  // optional: pre-rendered cutscene frames only
    // Without the tone pass the display keeps its depth buffer: native frames still draw on it directly
    // and only PicaScale's scaled frames go through the offscreen target.
    target_ = C3D_RenderTargetCreate(240, 400, rgb565 ? GPU_RB_RGB565 : GPU_RB_RGBA8,
                                   tone_pass_ ? C3D_DEPTHTYPE(-1) : C3D_DEPTHTYPE(GPU_RB_DEPTH24_STENCIL8));
    if (!target_) return false;
    C3D_RenderTargetSetOutput(target_, GFX_TOP, GFX_LEFT, displayTransferFlags(rgb565));

    dvlb_ = DVLB_ParseFile((u32*)world_shader_shbin, world_shader_shbin_size);
    if (!dvlb_) return false;
    shaderProgramInit(&program_);
    shaderProgramSetVsh(&program_, &dvlb_->DVLE[0]);
    C3D_BindProgram(&program_);
    loc_mvp_ = shaderInstanceGetUniformLocation(program_.vertexShader, "mvp");
    loc_uv_ = shaderInstanceGetUniformLocation(program_.vertexShader, "uvScale");
    loc_sh_[0] = shaderInstanceGetUniformLocation(program_.vertexShader, "shR");
    loc_sh_[1] = shaderInstanceGetUniformLocation(program_.vertexShader, "shG");
    loc_sh_[2] = shaderInstanceGetUniformLocation(program_.vertexShader, "shB");
    loc_world_key_dir_ = shaderInstanceGetUniformLocation(program_.vertexShader,"keyDirection");
    loc_world_key_color_ = shaderInstanceGetUniformLocation(program_.vertexShader,"keyColor");
    loc_sway_ = shaderInstanceGetUniformLocation(program_.vertexShader, "sway");
    loc_flow_ = shaderInstanceGetUniformLocation(program_.vertexShader, "flow");
    C3D_FVUnifSet(GPU_VERTEX_SHADER, loc_sway_, 0, 0, 0, 0);  // still vertices multiply it by 0: it has to be a number
    loc_lamp_at_ = shaderInstanceGetUniformLocation(program_.vertexShader, "lampAt");
    loc_lamp_scale_ = shaderInstanceGetUniformLocation(program_.vertexShader, "lampScale");
    loc_lamp_color_ = shaderInstanceGetUniformLocation(program_.vertexShader, "lampColor");
    C3D_FVUnifSet(GPU_VERTEX_SHADER, loc_lamp_at_, 0, 0, 0, 1);  // no lamp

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
    return loc_mvp_ >= 0 && loc_uv_ >= 0 && loc_sh_[0] >= 0 && loc_sway_ >= 0 && loc_flow_ >= 0 && loc_lamp_at_ >= 0 && sk_mvp_ >= 0 && sk_bones_ >= 0 && sk_dqs_ >= 0;
}

void Renderer::shutdown() {
    unbindScene();
    ps_pass_.shutdown();
    ps_tel_.active = false;
    tone_pass_ = false;
    ps_release_target_ = TargetRelease::None;
    screen_dither_.shutdown();
    screen_image_.shutdown();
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
    fog_refresh_=true;  // the first frame rebuilds the fog LUTs and drops the bound copies
    deferred_capacity_ = scene->cell_count * 2 + 16;
    deferred_geometry_ = static_cast<void**>(malloc(sizeof(void*) * deferred_capacity_));
    if (!deferred_geometry_ || !textures_.init(scene, texture_dir)) return false;
    setupFog();
    return true;
}

void Renderer::unbindScene() {
    stereo_half_=0;settings_.stereo_eye=0;
    setWorldLighting(nullptr);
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
    if(!lighting || !scene_ || !lighting->ready() || !lighting->worldPartCount())return true;
    auto** zones=static_cast<const dsl::LightZone**>(calloc(scene_->part_count?scene_->part_count:1,sizeof(*world_zones_)));
    const uint32_t fog_count=lighting->fogCount();
    auto* fogs=static_cast<WorldFogCache*>(calloc(fog_count?fog_count:1,sizeof(WorldFogCache)));
    if(!zones || !fogs){free(zones);free(fogs);return false;}
    for(uint32_t i=0;i<scene_->part_count;++i)zones[i]=lighting->worldZone(scene_->parts[i].name);
    for(uint32_t i=0;i<fog_count;++i) {
        FogOverride source;
        fogs[i].active=lighting->worldFogRecord(uint16_t(i),&source);
        if(!fogs[i].active)continue;
        float values[256];fogLutArray(source.visibility,values);FogLut_FromArray(&fogs[i].lut,values);
        FogOverride background;
        if(lighting->worldFogRecord(uint16_t(i),&background,settings_.background_far)) {
            fogLutArray(background.visibility,values);FogLut_FromArray(&fogs[i].background_lut,values);
        }
        fogs[i].color=uint32_t(source.color[0]*255)|(uint32_t(source.color[1]*255)<<8)|(uint32_t(source.color[2]*255)<<16);
    }
    world_zones_=zones;world_fogs_=fogs;world_fog_count_=fog_count;world_lighting_=lighting;
    return true;
}

void Renderer::setupFog() {
    float data[256], visibility[kFogLutEntries];
    auto curve=engineFogCurve(settings_.fog_near,settings_.fog_far,scene_->info->fog_color);
    if(settings_.distance_fog)curve=distanceFogCurve(curve);
    if(settings_.fog_wall)curve=fogWallCurve(curve,settings_.fog_far,settings_.fog_wall_clear);
    fogVisibilityLut(curve,settings_.znear,settings_.zfar,visibility,settings_.fog_depth);
    fogLutArray(visibility,data);
    FogLut_FromArray(&fog_lut_, data);
}

void Renderer::setViewRange(float zfar, float fog_far, float fog_wall_clear) {
    settings_.zfar=zfar;settings_.fog_far=fog_far;settings_.fog_wall_clear=fog_wall_clear;
    refreshFog();
}

void Renderer::setCharacterKeyLight(const float dir[3], const float color[3]) {
    has_key_ = dir && color;
    for (int k = 0; k < 3; k++) {
        key_dir_[k] = has_key_ ? dir[k] : 0.0f;
        key_color_[k] = has_key_ ? color[k] : 0.0f;
    }
}

void Renderer::setCharacterClip(const float plane[4]) {
    has_clip_ = plane != nullptr;
    if (plane) std::memcpy(clip_plane_, plane, sizeof(clip_plane_));
}

void Renderer::clearCharacterKeyLight() { setCharacterKeyLight(nullptr, nullptr); }

void Renderer::setFogOverride(const FogOverride* world, const FogOverride* characters) {
    fog_world_=world;
    fog_chars_=characters ? characters : world; // Source fog, as in Standard character rendering.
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
    for(unsigned k=0;k<3;++k)c[k]=uint32_t((scene_?scene_->info->fog_color[k]:0)*255);
    return c[0]|(c[1]<<8)|(c[2]<<16);
}
void Renderer::rebuildWorldFog(){
    for(uint32_t i=0;world_lighting_&&i<world_fog_count_;++i){
        FogOverride source;if(!world_lighting_->worldFogRecord(uint16_t(i),&source))continue;
        float data[256];fogLutArray(source.visibility,data);FogLut_FromArray(&world_fogs_[i].lut,data);
        FogOverride background;
        if(world_lighting_->worldFogRecord(uint16_t(i),&background,settings_.background_far)) {
            fogLutArray(background.visibility,data);FogLut_FromArray(&world_fogs_[i].background_lut,data);
        }
        world_fogs_[i].color=uint32_t(source.color[0]*255)|(uint32_t(source.color[1]*255)<<8)|(uint32_t(source.color[2]*255)<<16);
    }
}
void Renderer::refreshFog(){
    if(!scene_)return;
    setupFog();rebuildWorldFog();
    fog_world_built_=fog_chars_built_=nullptr;  // rebuild the bound LUTs at the next draw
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
    if (ps_release_target_ != TargetRelease::None) {
        // The offscreen target that PicaScale gave up in the last frame goes back here, between frames:
        // citro3d panics (svcBreak) on C3D_RenderTargetDelete inside a frame. The delete waits for the
        // GPU to finish that frame, as C3D_FrameBegin would. A pending On keeps an intact target.
        picascale::UpscaleConfig next = ps_pending_;
        picascale::sanitize(&next);
        if (ps_release_target_ == TargetRelease::Always || !(ps_pending_set_ && next.enabled())) {
            ps_release_target_ = TargetRelease::None;
            if (!tone_pass_) screen_dither_.shutdown();
        }
    }
    if (pacer_.on()) {
        while (pacer_.early(C3D_FrameCounter(0))) C3D_FrameSync();  // one refresh at a time
        // A stereo pair queues its left eye's copy to the screen early in the frame: it still starts on a refresh.
        C3D_FrameBegin(stereo_half_ > 0 ? C3D_FRAME_SYNCDRAW : 0);
        pacer_.begin(C3D_FrameCounter(0));
    } else C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
    frame_cmd_base_ = gpuCmdBuf;
    frame_cmd_words_ = gpuCmdBufSize;
    textures_.setFrameOpen(true);
    float wait = float(svcGetSystemTick() - t0) / float(SYSCLOCK_ARM11 / 1000);
    submit_draws_ = 0;
    submit_splits_ = 0;
    submit_early_ = false;  // C3D_FrameBegin stopped and cleared the GX queue
    flushDeferred();  // the previous frame's GPU work is complete here
    if(fog_refresh_){fog_refresh_=false;refreshFog();}
    gfxSet3D(stereo_half_>0);
    if (ps_pending_set_) {  // the GPU has finished the previous frame: targets may change here
        ps_pending_set_ = false;
        applyPicaScale(ps_pending_);
    }
    choosePicaScale();
    beginEye(false);
    return wait;
}

void Renderer::setupPicaScale(const picascale::UpscaleConfig& config) {
    using namespace picascale;
    ps_cfg_ = config;
    sanitize(&ps_cfg_);
    // Counters survive a runtime change (setPicaScale); init starts from a fresh Telemetry.
    ps_tel_.configured = true;
    ps_tel_.mode = ps_cfg_.mode;
    ps_tel_.resolution_mode = ps_cfg_.resolutionMode;
    ps_tel_.init_error = "";
    bool ok = true;
    if (!screen_dither_.active()) {
        // No tone pass: PicaScale owns the offscreen target (256x512 RGBA8 + D24S8 in VRAM).
        // A failed init may have created part of the target: released between frames (beginFrame).
        ok = screen_dither_.init();
        if (ok) ps_tel_.vram_bytes = ScreenDither::kVramBytes;
        else { ps_release_target_ = TargetRelease::Always; ps_tel_.init_error = "offscreen target allocation failed"; }
    }
    if (ok && !ps_pass_.ready() && !ps_pass_.init()) {
        ok = false;
        ps_pass_.shutdown();
        ps_tel_.init_error = "reconstruction pass initialisation failed";
        if (!tone_pass_) { ps_release_target_ = TargetRelease::Always; ps_tel_.vram_bytes = 0; }
    }
    if (ok) ps_release_target_ = TargetRelease::None;  // On again before beginFrame released it: keep the target
    ps_tel_.active = ok;
    if (!ok) ++ps_tel_.fallback_events;
    drs_.configure(ps_cfg_.drs, ps_cfg_.minScale, ps_cfg_.maxScale, ps_cfg_.maxScale);
    ps_frames_ = ps_cycle_index_ = 0;
}

void Renderer::applyPicaScale(const picascale::UpscaleConfig& requested) {
    using namespace picascale;
    UpscaleConfig c = requested;
    sanitize(&c);
    if (!c.enabled()) {
        // Off: native frames draw as before. Without the tone pass nothing else uses the offscreen
        // target, so its VRAM goes back to the texture cache: the next beginFrame releases it before
        // the frame opens (this frame no longer draws on it).
        ps_cfg_ = c;
        ps_tel_.active = false;
        ps_tel_.mode = c.mode;
        ps_tel_.resolution_mode = c.resolutionMode;
        if (!tone_pass_ && screen_dither_.active()) { ps_release_target_ = TargetRelease::IfStillOff; ps_tel_.vram_bytes = 0; }
        return;
    }
    if (!screen_dither_.active() && vramSpaceFree() < ScreenDither::kVramBytes) {
        // Allocating anyway would push streamed textures out of VRAM into the linear heap.
        ps_cfg_ = c;
        ps_tel_.configured = true;
        ps_tel_.active = false;
        ps_tel_.mode = c.mode;
        ps_tel_.resolution_mode = c.resolutionMode;
        ps_tel_.init_error = "not enough free VRAM for the offscreen target";
        ++ps_tel_.fallback_events;
        return;
    }
    setupPicaScale(c);  // allocates what is missing, reconfigures the controller (starts at maxScale)
}

void Renderer::choosePicaScale() {
    using namespace picascale;
    frame_vp_ = Viewport();
    float s = 1.0f;
    // Only map frames: menus and the title screen draw no streamed world worth scaling.
    if (ps_tel_.active && scene_) {
        if (ps_cfg_.cycleFrames) {
            const uint32_t index = (ps_frames_ / ps_cfg_.cycleFrames) % kProfileCount;
            if (index != ps_cycle_index_) { ps_cycle_index_ = index; ++ps_tel_.scale_changes; ps_tel_.last_reason = SwitchReason::Cycle; }
            s = kProfiles[index].scale;
        } else if (ps_cfg_.resolutionMode == ResolutionMode::Fixed) {
            s = ps_cfg_.renderScale;
            ps_tel_.last_reason = SwitchReason::Fixed;
        } else {
            s = drs_.scale();
        }
        ++ps_frames_;
        frame_vp_ = viewportForScale(s);
        if (frame_vp_.native()) s = 1.0f;
    }
    if (frame_vp_.native()) ++ps_tel_.native_frames;
    ps_tel_.scale = s;
    ps_tel_.viewport = frame_vp_;
}

void Renderer::observePicaScale(const picascale::FrameTiming& t) {
    using namespace picascale;
    if (!ps_tel_.active) return;
    if (ps_cfg_.resolutionMode == ResolutionMode::Dynamic && !ps_cfg_.cycleFrames) {
        drs_.observe(t);
        ps_tel_.scale_changes = drs_.changes();
        ps_tel_.last_reason = drs_.lastReason();
        ps_tel_.bottleneck = drs_.bottleneck();
    } else if (t.representative && t.gpu_ms > 0) {
        ps_tel_.bottleneck = t.gpu_ms >= t.cpu_ms ? Bottleneck::Gpu : Bottleneck::Cpu;
    }
}

void Renderer::beginEye(bool right) {
    settings_.stereo_eye=right ? stereo_half_ : -stereo_half_;
    // SetOutput does not remove an existing link under the other eye's index.
    if(target_->side!=(right ? GFX_RIGHT : GFX_LEFT))C3D_RenderTargetDetachOutput(target_);
    C3D_RenderTargetSetOutput(target_,GFX_TOP,right ? GFX_RIGHT : GFX_LEFT,
                             displayTransferFlags(rgb565_));
    const float* fc = scene_ ? scene_->info->fog_color : nullptr;
    u32 clear = fc ? (u32(fc[0] * 255) << 24) | (u32(fc[1] * 255) << 16) | (u32(fc[2] * 255) << 8) | 0xFF : 0x101418FF;
    if (settings_.fog_wall && settings_.fog && scene_) {
        // Exactly the colour fully fogged world draws reach, so the far edge has nothing to show.
        const u32 f = fog_world_ ? packFogColor(fog_world_->color) : fallbackFogColor();
        clear = ((f & 0xFF) << 24) | (((f >> 8) & 0xFF) << 16) | (((f >> 16) & 0xFF) << 8) | 0xFF;
    }
    eye_scaled_ = ps_tel_.active && !frame_vp_.native();
    if(screen_dither_.active() && (tone_pass_ || eye_scaled_)) {
        if (eye_scaled_) screen_dither_.begin(clear, frame_vp_.w, frame_vp_.h);
        else screen_dither_.begin(clear);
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
    // The right submission swaps the completed pair together. No extra target
    // or per-frame allocation is needed.
    // Early-submit mode may already be consuming the queue. Flush the HUD and
    // effects before appending their final commands and the left-eye transfer.
    flushLinearHeap();
    const uint32_t left_words=uint32_t(gpuCmdBuf-frame_cmd_base_)+gpuCmdBufOffset;
    const bool fits=frame_cmd_base_ && stereoRightEyeFits(left_words,gpuCmdBufSize-gpuCmdBufOffset);
    if(stereo_overlap_ && g_citro3d_queue && fits) {
        // One GX queue, run in order: the left list (it flushes its own split words), the left
        // transfer, then the right eye's clear. The right eye's commands follow the left eye's in
        // the command buffer and reach the queue at its later splits and C3D_FrameEnd, which
        // swaps the pair (endFrame's early-submit path). The GPU draws the left eye meanwhile.
        C3D_FrameSplit(GX_CMDLIST_FLUSH);
        C3D_FrameBufTransfer(&target_->frameBuf,GFX_TOP,GFX_LEFT,target_->transferFlags);
        target_->used=false;
        if(!submit_early_){gxCmdQueueRun(g_citro3d_queue);submit_early_=true;}
        submit_draws_=0;  // submit_splits_ keeps counting this frame's queue entries
        ++stereo_stats_.overlapped;
        beginEye(true);
        return 0.0f;
    }
    if(stereo_overlap_ && g_citro3d_queue && !fits)++stereo_stats_.full;
    ++stereo_stats_.waited;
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

float Renderer::cmdBufUsage() const {
    if(!frame_cmd_base_ || !frame_cmd_words_)return C3D_GetCmdBufUsage();
    return float(uint32_t(gpuCmdBuf-frame_cmd_base_)+gpuCmdBufOffset)/float(frame_cmd_words_);
}

void Renderer::finishWorld(RenderStats* stats) {
    // UI/dither/fades use screen-space Z, never the world's W-buffer mapping.
    C3D_DepthMap(true,-1.0f,0.0f);
    // A running GX queue starts the present's split list at once, ahead of C3D_FrameEnd(0)'s
    // flush: flush what the CPU wrote since the last flush (e.g. linear texels tex3ds imported
    // in this frame), and let the list flush its own words.
    const bool running=submit_early_ && screen_dither_.pending();
    if(running)flushLinearHeap();
    const uint8_t split=running ? GX_CMDLIST_FLUSH : 0;
    if (eye_scaled_ && !screen_image_drawn_) {
        // PicaScale: the low-resolution world is reconstructed on the display target before the HUD.
        if (screen_dither_.beginResolve(target_, split)) {
            const u64 t0 = svcGetSystemTick();
            bool fell_back = false;
            const unsigned stages = ps_pass_.draw(screen_dither_.color(), frame_vp_, ps_cfg_.mode, ps_cfg_.sharpness,
                                                  ps_cfg_.sharpenAxis, tone_pass_ ? &tone_ : nullptr, &fell_back);
            const float ms = float(svcGetSystemTick() - t0) / float(SYSCLOCK_ARM11 / 1000);
            ps_tel_.last_present_cpu_ms = ms;
            ps_tel_.present_cpu_ms_sum += ms;
            ps_tel_.tev_stages = stages;
            if (fell_back) ++ps_tel_.sharpen_tone_fallbacks;
            if (stages) ++ps_tel_.presents;
            if (stages && stats) {
                ++stats->draw_calls;stats->triangles+=picascale::ReconstructionPass::kTriangles;
                stats->vertices+=picascale::ReconstructionPass::kVertices;stats->texture_binds+=3;
            }
        }
    } else if(screen_dither_.present(target_,screen_image_drawn_ ? nullptr : (tone_pass_ ? &tone_ : nullptr),split) && stats) {
        ++stats->draw_calls;stats->triangles+=2;stats->vertices+=4;stats->texture_binds+=3;
    }
    screen_image_drawn_=false;
}
bool Renderer::drawScreenImage(const C3D_Tex& image) {
    C3D_DepthMap(true,-1.0f,0.0f);
    // Pre-rendered frames are native: a scaled eye draws them over the whole offscreen area and is
    // then presented 1:1 (finishWorld), not reconstructed.
    if (eye_scaled_) C3D_SetViewport(0, 0, 240, 400);
    if(!screen_image_.draw(image))return false;
    screen_image_drawn_=true;
    return true;
}
bool Renderer::setFrameRate(float fps, bool catch_up) {
    const uint32_t every = catch_up ? refreshesPerFrame(fps) : 0;
    pacer_.configure(every);
    C3D_FrameRate(every ? 60.0f : fps);
    return every != 0;
}

void Renderer::endFrame() {
    finishWorld();
    // A frame that started at once may end while the last picture still waits for the refresh that shows it, and then
    // its own copy to the screen must not overtake that refresh. A frame the GPU draws for longer than one refresh
    // cannot; a light one waits here.
    for (int refresh = 0; refresh < 2 && pacer_.on() && C3D_GetDrawingTime() < kRefreshMs &&
                          (gspIsPresentPending(GSP_SCREEN_TOP) || gspIsPresentPending(GSP_SCREEN_BOTTOM)); ++refresh)
        gspWaitForVBlank();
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
    const bool available = g_citro3d_queue != nullptr;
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
    C3D_FVUnifSet(GPU_VERTEX_SHADER, loc_lamp_at_, 0, 0, 0, 1);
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
        // stage 0: lerp(diffuse, diffuse2, vertex alpha), as the game's pixel shaders mix them (alpha 1 = the second
        // layer: FRPG_Phn_DifSpcBmpMul*.fpo); stage 1: (lightmap + ambient) * prev * 2
        C3D_TexEnvSrc(env, C3D_RGB, GPU_TEXTURE2, GPU_TEXTURE0, GPU_PRIMARY_COLOR);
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
    // A pass that hands its commands to the GPU part way (submit_split) cannot be replayed: not compared.
    const bool splits = submit_split_draws_ && pass != SceneDrawPass::Transparent;
    submitPass(!splits, 0, stats, [&](RenderStats* st, bool fast) { drawSceneList(scene, list, view, sh, st, pass, fast); });
}

// Runs draw(stats, fast), which counts its draws in list_draws_ and fast_draws_.
template <typename Draw>
void Renderer::submitPass(bool replayable, uint32_t bone_rows, RenderStats* stats, const Draw& draw) {
    uint32_t size = 0;
    const uint32_t begin = Citro3dFastDraw::commandOffset(&size);
    // fast_submit=2 also submits the pass through citro3d first (room for both is needed).
    if (fast_submit_ != 2 || !replayable || begin > size / 2) {
        draw(stats, fast_submit_ != 0);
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
    const bool fog_color = fog_color_overridden_;
    const RenderStats input = stats ? *stats : RenderStats();
    RenderStats reference = input, shortcut = input;
    draw(&reference, false);
    const uint32_t middle = Citro3dFastDraw::commandOffset(&size);
    Citro3dFastDraw::capture(after);
    Citro3dFastDraw::restore(before);
    fog_color_overridden_ = fog_color;
    draw(&shortcut, true);
    const uint32_t end = Citro3dFastDraw::commandOffset(&size);
    const int state = Citro3dFastDraw::compareState(after, uint32_t(sk_bones_), bone_rows);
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

void Renderer::mapWorldDepth(bool decal) {
    const DepthMapping map = decal ? decalDepthMapping(settings_.fog_depth, settings_.znear, settings_.zfar)
                                   : DepthMapping{fogDepthScale(settings_.fog_depth, settings_.znear), 0.0f};
    C3D_DepthMap(settings_.fog_depth == FogDepthMode::Perspective, map.scale, map.offset);
}

void Renderer::drawSceneList(const Scene& scene, const DrawList& list, const Mat4& view,
                             const float sh[3][4], RenderStats* stats, SceneDrawPass pass, bool fast) {
    if(pass!=SceneDrawPass::Transparent){last_world_view_=view;last_world_fov_=settings_.fovy_deg;}
    const SceneData& s = scene.data();
    RenderStats st=pass==SceneDrawPass::Transparent && stats ? *stats : RenderStats();
    C3D_BindProgram(&program_);  // characters switch to the skinned program after this
    C3D_Mtx proj, proj_bg, mvp, vd;
    worldProjection(&proj,settings_,settings_.znear,settings_.zfar);
    worldProjection(&proj_bg,settings_,1.0f,settings_.background_far);
    int cur_pass = -1, cur_env = -1, cur_blend = -1, cur_cull = -1, cur_vf = -1, cur_unlit = -1;
    int cur_vertex_opacity = -1, cur_decal = -1;
    float cur_unlit_gain = -1;
    uint32_t cur_tint = 0;
    uint32_t cur_chunk = 0xFFFFFFFF;
    const dsl::LightZone* cur_light_zone=nullptr;
    const float (*cur_light_sh)[4]=nullptr;
    int cur_part_fog=-2;
    float cur_light[5][4];  // shR/G/B, key direction and colour as uploaded by this call
    bool light_uploaded=false;
    const int light_locations[5]={loc_sh_[0],loc_sh_[1],loc_sh_[2],loc_world_key_dir_,loc_world_key_color_};
    C3D_Tex* cur_tex[3] = {nullptr, nullptr, nullptr};
    const uint8_t* cur_vbuf = nullptr;
    float cur_uv[3] = {-1, -1, -1};
    float cur_sway[3];
    bool sway_uploaded = false;
    float cur_flow[2] = {0, 0};
    C3D_FVUnifSet(GPU_VERTEX_SHADER, loc_flow_, 0, 0, 0, 0);  // always: the skinned shader's registers are the same ones
    const bool lamp = lamp_lit_ && lamp_.fade_end > lamp_.fade_begin;
    const float lamp_fade = lamp ? 1.0f / (lamp_.fade_end - lamp_.fade_begin) : 0.0f;
    if (lamp) C3D_FVUnifSet(GPU_VERTEX_SHADER, loc_lamp_color_, lamp_.color[0], lamp_.color[1], lamp_.color[2], lamp_fade);
    else C3D_FVUnifSet(GPU_VERTEX_SHADER, loc_lamp_at_, 0, 0, 0, 1);  // always: the skinned shader's bones share the register
    const bool split_submit = submit_split_draws_ && pass != SceneDrawPass::Transparent;
    Citro3dFastDraw shortcut;
    fast_draws_ = 0;
    list_draws_ = 0;

    for (int i = 2; i < 6; i++) C3D_TexEnvInit(C3D_GetTexEnv(i));

    for (uint32_t i = 0; i < list.count; i++) {
        const DrawItem& item = list.items[i];
        if(!validSceneDraw(s,item,list.run_triangles)){++st.invalid_draws;continue;}
        const dsf::Batch& b = s.batches[item.batch];
        const dsf::Material& m = s.materials[b.material];
        const bool two_sided=m.cull!=0;
        if((pass==SceneDrawPass::Opaque && m.pass==dsf::kPassTransparent) ||
           (pass==SceneDrawPass::Transparent && m.pass!=dsf::kPassTransparent))continue;
        const dsf::Chunk& ch = s.chunks[item.chunk];
        const uint8_t* blob = scene.cellBlob(ch.cell, b.lod);
        if (!blob) continue;

        // State below that is not a texture, the vertex buffer or a vertex uniform is given to citro3d;
        // whether its own draw has to write it is asked once all of it is known (Citro3dFastDraw::covers).
        bool through_citro3d = !fast;
        if (m.pass != cur_pass) {
            cur_pass = m.pass;
            if (m.pass == dsf::kPassBackground) {
                // Same source FogBank, but a LUT for background projection near=1/far=background_far.
                C3D_DepthMap(!settings_.distance_fog,-1.0f,0.0f);
                C3D_DepthTest(true, GPU_ALWAYS, GPU_WRITE_COLOR);
                C3D_FogGasMode(GPU_NO_FOG, GPU_PLAIN_DENSITY, false);
            } else {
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
            cur_decal = -1;
            st.state_changes++;
        }
        // Changes only together with the pass or the blend mode, which are written in the same block of registers.
        const int decal = m.pass == dsf::kPassTransparent || m.blend == dsf::kBlendAlphaTest ? 1 : 0;
        if (m.pass != dsf::kPassBackground && decal != cur_decal) {
            cur_decal = decal;
            mapWorldDepth(decal);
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
        }
        int env = envSetupFor(m.type);
#if DS_RENDER_DIAGNOSTICS
        if(debug_.no_lightmap && (env==kEnvLightmap || env==kEnvBlend2))env=kEnvDiffuse;
        if(debug_.mode==RenderDebugMode::Unlit)env=kEnvDiffuse;
#endif
        if (env != cur_env) {
            setupTexEnv(env);
            cur_env = env;
            cur_vertex_opacity = -1;
            cur_unlit_gain = -1;
            cur_tint = 0;
            st.state_changes++;
        }
        const int vertex_opacity = worldVertexOpacity(m.type, m.blend);
        if (vertex_opacity != cur_vertex_opacity) {
            C3D_TexEnvFunc(C3D_GetTexEnv(0), C3D_Alpha, vertex_opacity ? GPU_MODULATE : GPU_REPLACE);
            cur_vertex_opacity = vertex_opacity;
            ++st.state_changes;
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
        }
        // A second set of lights changes what the lightmaps hold: one more stage, 128 = 1.
        const uint32_t tint = (env==kEnvLightmap || env==kEnvBlend2) && world_zone ? world_lighting_->worldTint(world_zone) : 0;
        if(tint != cur_tint) {
            cur_tint = tint;
            auto* stage=C3D_GetTexEnv(2);
            C3D_TexEnvInit(stage);
            if(tint) {
                C3D_TexEnvSrc(stage,C3D_RGB,GPU_PREVIOUS,GPU_CONSTANT,GPU_PREVIOUS);
                C3D_TexEnvFunc(stage,C3D_RGB,GPU_MODULATE);
                C3D_TexEnvColor(stage,tint);
                C3D_TexEnvScale(stage,C3D_RGB,GPU_TEVSCALE_2);
            }
            ++st.state_changes;
        }
        if (m.blend != cur_blend) {
            cur_blend = m.blend;
            C3D_AlphaTest(m.blend == dsf::kBlendAlphaTest, GPU_GREATER, kAlphaCutoff);
            if (m.blend == dsf::kBlendAlpha)
                C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA, GPU_SRC_ALPHA,
                               GPU_ONE_MINUS_SRC_ALPHA);
            else if (m.blend == dsf::kBlendAdd)
                C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_SRC_ALPHA, GPU_ONE, GPU_SRC_ALPHA, GPU_ONE);
            else
                C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, GPU_ZERO, GPU_ONE, GPU_ZERO);
            st.state_changes++;
        }
        if (int(two_sided) != cur_cull) {
            cur_cull = int(two_sided);
            C3D_CullFace((two_sided
#if DS_RENDER_DIAGNOSTICS
                         || debug_.no_cull
#endif
                        ) ? GPU_CULL_NONE : GPU_CULL_BACK_CCW);
            st.state_changes++;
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
        }
#endif
        if (b.vertex_format != cur_vf) {
            setupAttribs(b.vertex_format);
            cur_vf = b.vertex_format;
            cur_vbuf = nullptr;
        }
        // Lightmapped surfaces retain baked direct illumination. For surfaces
        // without lightmaps, recover the MSB part's source LightBank instead of
        // lighting the entire scene with only the player's EnvDif cube.
        const int context=scene.chunkContext(item.chunk,list.display_groups,list.use_draw_groups);
        const float (*source_sh)[4]=context>=0 ? s.envs[s.contexts[context].env].sh : sh;
        const auto* light_zone=m.type==dsf::kMatLit && world_lighting_ && !unlit ? world_zone : nullptr;
        uint32_t light_changed = 0;  // vectors of cur_light to upload before this draw
        if (unlit != cur_unlit || light_zone!=cur_light_zone || source_sh!=cur_light_sh) {
            cur_unlit = unlit;
            cur_light_zone=light_zone;
            cur_light_sh=source_sh;
            lighting::CharacterLight light;
            const bool use_source=light_zone && world_lighting_->worldLight(light_zone,source_sh,&light);
            float next[5][4];
            for (int c = 0; c < 3; c++) {
                const float* source=use_source?light.sh[c]:source_sh[c];
                for(int k=0;k<4;++k)next[c][k]=unlit ? (k==3 ? 0.5f : 0.0f) : source[k];
            }
            for(int k=0;k<3;++k){
                next[3][k]=use_source?light.key_dir[k]:0;
                next[4][k]=use_source?light.key_color[k]:0;
            }
            next[3][3]=next[4][3]=0;
            // Most zones share some of their light: upload only the vectors whose bits changed.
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
            if (t != cur_tex[u]) {
                C3D_TexSetFilter(t,GPU_LINEAR,GPU_LINEAR);
                bind[u] = t;
                cur_tex[u] = t;
                st.texture_binds++;
                if (!through_citro3d && !Citro3dFastDraw::plainTexture(t)) through_citro3d = true;
            }
        }
        bool matrix = false;
        float lamp_at[4], lamp_scale[4];
        if (item.chunk != cur_chunk) {
            cur_chunk = item.chunk;
            if (fast) chunkView(view, ch.dq_scale, ch.dq_offset, &vd);
            else toC3D(view * dequantMatrix(ch.dq_scale, ch.dq_offset), &vd);
            Mtx_Multiply(&mvp, m.pass == dsf::kPassBackground ? &proj_bg : &proj, &vd);
            matrix = true;
            st.matrix_uploads++;
            if (lamp) {
                const float at[3] = {lamp_.at.x, lamp_.at.y, lamp_.at.z};
                for (int k = 0; k < 3; k++) {
                    lamp_scale[k] = ch.dq_scale[k];
                    lamp_at[k] = ch.dq_scale[k] != 0.0f ? (at[k] - ch.dq_offset[k]) / ch.dq_scale[k] : 0.0f;
                }
                lamp_scale[3] = lamp_.fade_end * lamp_fade;
                lamp_at[3] = 0.0f;
            }
        }
        bool uv = false;
        if (b.uv_scale[0] != cur_uv[0] || b.uv_scale[1] != cur_uv[1] || b.uv_scale[2] != cur_uv[2]) {
            memcpy(cur_uv, b.uv_scale, sizeof(cur_uv));
            uv = true;
        }
        // Everything else has 0 in its vertices and takes no notice of what the last plant left in the register.
        bool sway = false;
        if (m.reserved & dsf::kSwayMoves) {
            float next[3];
            sway_.shift(m.reserved, ch.dq_scale, next);
            if (!sway_uploaded || memcmp(next, cur_sway, sizeof(next))) {
                memcpy(cur_sway, next, sizeof(next));
                sway = sway_uploaded = true;
            }
        }
        bool flow = false;
        if (m.reserved >> dsf::kFlowShift || cur_flow[0] != 0 || cur_flow[1] != 0) {
            float next[2];
            flow_.shift(m.reserved, b.uv_scale[0], next);
            if (next[0] != cur_flow[0] || next[1] != cur_flow[1]) {
                memcpy(cur_flow, next, sizeof(next));
                flow = true;
            }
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
        // The runs in view, or the whole batch (Scene::buildDrawList).
        const uint32_t first_index = item.runs ? item.first * list.run_triangles * 3 : 0;
        const uint32_t index_count = item.runs ? std::min(item.runs * list.run_triangles * 3, b.index_count - first_index) : b.index_count;
        const uint8_t* indices = blob + b.index_offset + first_index * 2;
        uint32_t indices_pa = 0;
        if (!through_citro3d) {
            // Below the attribute buffer base citro3d would skip the draw (or the buffer): leave it to citro3d.
            indices_pa = Citro3dFastDraw::physical(indices);
            through_citro3d = indices_pa < Citro3dFastDraw::kBufferBase || !shortcut.hasRoom() || !shortcut.covers() ||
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
            if (matrix && lamp) {
                C3D_FVUnifSet(GPU_VERTEX_SHADER, loc_lamp_at_, lamp_at[0], lamp_at[1], lamp_at[2], lamp_at[3]);
                C3D_FVUnifSet(GPU_VERTEX_SHADER, loc_lamp_scale_, lamp_scale[0], lamp_scale[1], lamp_scale[2], lamp_scale[3]);
            }
            if (uv) C3D_FVUnifSet(GPU_VERTEX_SHADER, loc_uv_, b.uv_scale[0], b.uv_scale[1], b.uv_scale[2], 0.0f);
            if (sway) C3D_FVUnifSet(GPU_VERTEX_SHADER, loc_sway_, cur_sway[0], cur_sway[1], cur_sway[2], 0.0f);
            if (flow) C3D_FVUnifSet(GPU_VERTEX_SHADER, loc_flow_, cur_flow[0], cur_flow[1], 0.0f, 0.0f);
            if (buffer) {
                C3D_BufInfo* buf = C3D_GetBufInfo();
                BufInfo_Init(buf);
                BufInfo_Add(buf, vbuf, dsf::kVertexStride[b.vertex_format], attributes, permutation);
            }
            C3D_DrawElements(GPU_TRIANGLES, int(index_count), C3D_UNSIGNED_SHORT, indices);
        } else {
            for (int u = 0; u < 5; u++)
                if (light_changed & (1u << u))
                    shortcut.vec(light_locations[u], cur_light[u][0], cur_light[u][1], cur_light[u][2], cur_light[u][3]);
            for (int u = 0; u < 3; u++)
                if (bind[u]) shortcut.texture(u, bind[u]);
            if (matrix) shortcut.mtx4x4(loc_mvp_, mvp);
            if (matrix && lamp) {
                shortcut.vec(loc_lamp_at_, lamp_at[0], lamp_at[1], lamp_at[2], lamp_at[3]);
                shortcut.vec(loc_lamp_scale_, lamp_scale[0], lamp_scale[1], lamp_scale[2], lamp_scale[3]);
            }
            if (uv) shortcut.vec(loc_uv_, b.uv_scale[0], b.uv_scale[1], b.uv_scale[2], 0.0f);
            if (sway) shortcut.vec(loc_sway_, cur_sway[0], cur_sway[1], cur_sway[2], 0.0f);
            if (flow) shortcut.vec(loc_flow_, cur_flow[0], cur_flow[1], 0.0f, 0.0f);
            if (buffer) shortcut.buffer(vbuf, dsf::kVertexStride[b.vertex_format], uint32_t(attributes), permutation);
            shortcut.drawTriangles(index_count, indices_pa);
            ++fast_draws_;
        }
        st.draw_calls++;
        ++list_draws_;
        st.triangles += index_count / 3;
        if (split_submit && ++submit_draws_ >= submit_split_draws_) splitSubmit();
    }
    // Leave a neutral state for anything drawn afterwards.
    if (cur_flow[0] != 0 || cur_flow[1] != 0) C3D_FVUnifSet(GPU_VERTEX_SHADER, loc_flow_, 0, 0, 0, 0);
    if (cur_decal == 1) mapWorldDepth(false);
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

bool Renderer::beginCharacterUpload(const CharacterData& c, CharacterGpu* out, bool adopt) {
    *out = CharacterGpu();
    if(!c.vdat || !c.vdat_size){  // CPU upload data may already have been released
        if(adopt)freeCharacterVertices(const_cast<uint8_t*>(c.vdat));
        return false;
    }
    out->data = &c;
    // Adopted: c.vdat is linear memory from allocCharacterVertices, kept as this upload's (no copy).
    out->vdat = adopt ? const_cast<uint8_t*>(c.vdat) : static_cast<uint8_t*>(linearMemAlign(c.vdat_size, 16));
    out->textures = static_cast<C3D_Tex*>(calloc(c.texture_count ? c.texture_count : 1, sizeof(C3D_Tex)));
    out->tex_ok = static_cast<uint8_t*>(calloc(c.texture_count ? c.texture_count : 1, 1));
    if (!out->vdat || !out->textures || !out->tex_ok) {
        freeCharacter(out);
        return false;
    }
    if (!adopt) memcpy(out->vdat, c.vdat, c.vdat_size);
    GSPGPU_FlushDataCache(out->vdat, c.vdat_size);
    out->gpu_bytes = c.vdat_size;
    return true;
}

bool Renderer::importCharacterTexture(const CharacterData& c, uint32_t i, FILE* file, const uint8_t* memory,
                                      uint32_t memory_bytes, CharacterGpu* out) {
    const bool vram = textures_.characterFitsVram(c.textures[i].gpu_bytes);
    auto import = [&](bool to_vram) {
        return file ? Tex3DS_TextureImportStdio(file, &out->textures[i], nullptr, to_vram)
                    : Tex3DS_TextureImport(memory, memory_bytes, &out->textures[i], nullptr, to_vram);
    };
    Tex3DS_Texture t3x = import(vram);
    if (!t3x && vram && (!file || !fseek(file, 0, SEEK_SET)))
        t3x = import(false);
    if (!t3x) return false;
    Tex3DS_TextureFree(t3x);
    C3D_TexSetFilter(&out->textures[i], GPU_LINEAR, GPU_LINEAR);
    if (c.textures[i].mip_levels > 1)
        C3D_TexSetFilterMipmap(&out->textures[i], textures_.trilinear() ? GPU_LINEAR : GPU_NEAREST);
    C3D_TexSetWrap(&out->textures[i], GPU_REPEAT, GPU_REPEAT);
    out->tex_ok[i] = 1;
    out->gpu_bytes += c.textures[i].gpu_bytes;
    return true;
}

uint8_t* Renderer::allocCharacterVertices(uint32_t bytes) {
    return bytes ? static_cast<uint8_t*>(linearMemAlign(bytes, 16)) : nullptr;
}

void Renderer::freeCharacterVertices(uint8_t* vertices) {
    if (vertices) linearFree(vertices);
}

bool Renderer::loadCharacterAdopting(const CharacterData& c, const char* dir, CharacterGpu* out) {
    if (!beginCharacterUpload(c, out, true)) return false;
    loadCharacterTextures(c, dir, out, nullptr, nullptr);
    return true;
}

bool Renderer::loadCharacter(const CharacterData& c, const char* dir, CharacterGpu* out,
                             const CharacterGpu* texture_donor, const char* donor_dir) {
    if (!beginCharacterUpload(c, out, false)) return false;
    loadCharacterTextures(c, dir, out, texture_donor, donor_dir);
    return true;
}

void Renderer::loadCharacterTextures(const CharacterData& c, const char* dir, CharacterGpu* out,
                                     const CharacterGpu* texture_donor, const char* donor_dir) {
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
        if (!f && donor_dir && donor_dir[0]) {
            snprintf(path, sizeof(path), "%s/%s.t3x", donor_dir, c.textures[i].file);
            f=fopen(path,"rb");
        }
        if (!f) continue;
        importCharacterTexture(c, i, f, nullptr, 0, out);
        fclose(f);
    }
}

bool Renderer::loadCharacter(const CharacterData& c, const uint8_t* const* texture_data, const uint32_t* texture_bytes,
                             uint32_t texture_count, CharacterGpu* out) {
    if (texture_count != c.texture_count || (texture_count && (!texture_data || !texture_bytes))) {
        *out = CharacterGpu();
        return false;
    }
    if (!beginCharacterUpload(c, out, false)) return false;
    for (uint32_t i = 0; i < c.texture_count; i++)
        if (texture_data[i] && texture_bytes[i]) importCharacterTexture(c, i, nullptr, texture_data[i], texture_bytes[i], out);
    return true;
}

void Renderer::freeCharacter(CharacterGpu* g) {
    if (g->textures && g->data) {
        for (uint32_t i = 0; i < g->data->texture_count; i++)
            if (g->tex_ok && g->tex_ok[i] == 1) C3D_TexDelete(&g->textures[i]);
    }
    free(g->textures);
    free(g->tex_ok);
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
    const CharacterView seen = characterView(*g.data, skin, world3, eye, view, settings_);
    if (!seen.visible) return;
    submitPass(true, dsf::kMaxPalette * 3, stats, [&](RenderStats* st, bool fast) {
        drawCharacterBatches(g, seen.level, skin, world3, view, sh, disp_mask, st, fast);
    });
}

void Renderer::drawCharacterBatches(const CharacterGpu& g, uint32_t level, const Mat34* skin, const Mat34& world3,
                                    const Mat4& view, const float sh[3][4], CharacterDisplayMask disp_mask, RenderStats* stats,
                                    bool fast) {
    const CharacterData& c = *g.data;
    if (!fast_submit_ || !Citro3dFastDraw::programBound(&skin_program_)) C3D_BindProgram(&skin_program_);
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
    if (character_opacity_ < 1) {
        C3D_BlendingColor(uint32_t(std::fmax(0.0f, character_opacity_) * 255.0f) << 24);
        C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_CONSTANT_ALPHA, GPU_ONE_MINUS_CONSTANT_ALPHA, GPU_ONE, GPU_ZERO);
    } else C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, GPU_ZERO, GPU_ONE, GPU_ZERO);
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

    // MVP = projection * view * world (translate * rotate * uniform scale)
    Mat4 world = Mat4::identity();
    for (int r = 0; r < 3; r++)
        for (int col = 0; col < 4; col++) world.m[r][col] = world3.m[r][col];
    C3D_Mtx proj, vw, mvp;
    worldProjection(&proj,settings_,settings_.znear,settings_.zfar);
    toC3D(view * world, &vw);
    Mtx_Multiply(&mvp, &proj, &vw);
    float clip[4] = {};
    bool clipped = false;
    if (has_clip_) {  // with this eye's projection, as the vertices
        Mat4 p;
        for (int r = 0; r < 4; r++) {
            p.m[r][0] = proj.r[r].x;
            p.m[r][1] = proj.r[r].y;
            p.m[r][2] = proj.r[r].z;
            p.m[r][3] = proj.r[r].w;
        }
        clipped = clipSpacePlane(p * view, clip_plane_, clip);
    }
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

    int cur_mat = -1, cur_alpha = -1, cur_cull = -1;
    float cur_gain=-1;
    Citro3dFastDraw shortcut;
    fast_draws_ = 0;
    list_draws_ = 0;
    fast = fast && Citro3dFastDraw::physical(g.vdat) >= Citro3dFastDraw::kBufferBase;  // as in drawSceneList
    // A see-through character first takes its place in the depth buffer, or its far side would show through the near one.
    const uint32_t passes = character_opacity_ < 1 ? 2 : 1;
    if (clipped) beginClip(clip);  // no return and no command list split before endClip
    for (uint32_t draw = 0; draw < passes * c.batch_count; draw++) {
        const uint32_t bi = draw % c.batch_count;
        if (passes == 2 && bi == 0) {
            C3D_DepthTest(true, draw ? GPU_GEQUAL : GPU_GREATER, draw ? GPU_WRITE_COLOR : GPU_WRITE_DEPTH);
        }
        const dsf::SkinBatch& b = c.batches[bi];
        uint16_t part = c.materials[b.material].reserved;  // 1 + display-mask bit, 0 = always
        if (!characterPartVisible(part, disp_mask)) continue;
        const CharacterIndices indices = characterIndices(c, bi, level);
        if (!indices.count) continue;

        // Alpha test and culling are citro3d's to write; textures, uniforms and the buffer go to it or, when it
        // has nothing else pending, to the shortcut.
        const dsf::Material& m = c.materials[b.material];
        C3D_Tex* tex = nullptr;
        if (int(b.material) != cur_mat) {
            cur_mat = int(b.material);
            tex=g.tex_ok[m.tex[0]] ? &g.textures[m.tex[0]] : textures_.dummy();
            C3D_TexSetFilter(tex,GPU_LINEAR,GPU_LINEAR);
            const int alpha = m.blend == dsf::kBlendAlphaTest, cull = m.cull != 0;
            if (alpha != cur_alpha) C3D_AlphaTest(alpha, GPU_GREATER, kAlphaCutoff);
            if (cull != cur_cull) C3D_CullFace(cull ? GPU_CULL_NONE : GPU_CULL_BACK_CCW);
            cur_alpha = alpha;
            cur_cull = cull;
        }
        const bool direct = fast && shortcut.covers() && shortcut.hasRoom() && (!tex || Citro3dFastDraw::plainTexture(tex));
        auto vec = [&](int id, float x, float y, float z, float w) {
            if (direct) shortcut.vec(id, x, y, z, w);
            else C3D_FVUnifSet(GPU_VERTEX_SHADER, id, x, y, z, w);
        };
        auto bind = [&](int unit, C3D_Tex* t) {
            if (direct) shortcut.texture(unit, t);
            else C3D_TexBind(unit, t);
        };
        if (!list_draws_) {
            if (direct) shortcut.mtx4x4(sk_mvp_, mvp);
            else C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, sk_mvp_, &mvp);
            vec(sk_dqs_, dqs[0], dqs[1], dqs[2], 0.0f);
            vec(sk_dqo_, dqo[0], dqo[1], dqo[2], 0.0f);
            bind(1, textures_.dummy());
            bind(2, textures_.dummy());
        }
        // Reuse the existing SH/key uniforms: apply the source material factor before the
        // VSH clamps irradiance. No new texture, vertex attribute, shader instruction or draw.
        // Legacy DSA materials carry 1.0. Upload only when the scalar changes.
        if(m.lightmap_scale!=cur_gain) {
            cur_gain=m.lightmap_scale;
            const auto light=characterMaterialLight(model_sh,key ? key_color_ : nullptr,cur_gain);
            for(int k=0;k<3;++k)vec(sk_sh_[k],light.sh[k][0],light.sh[k][1],light.sh[k][2],light.sh[k][3]);
            if(sk_key_>=0)vec(sk_key_,light.key[0],light.key[1],light.key[2],0);
        }
        if (tex) bind(0, tex);
        if (direct) {
            shortcut.palette(sk_bones_, skin, b.palette, b.palette_count);
        } else {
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
        }
        if (key) vec(sk_uv_, b.uv_scale, kd[0], kd[1], kd[2]);
        else vec(sk_uv_, b.uv_scale, b.uv_scale, 0.0f, 0.0f);
        if (direct) {
            shortcut.buffer(g.vdat + b.vertex_offset, dsf::kSkinnedStride, 5, 0x43210);
            shortcut.drawTriangles(indices.count, Citro3dFastDraw::physical(g.vdat + indices.offset));
            ++fast_draws_;
        } else {
            C3D_BufInfo* buf = C3D_GetBufInfo();
            BufInfo_Init(buf);
            BufInfo_Add(buf, g.vdat + b.vertex_offset, dsf::kSkinnedStride, 5, 0x43210);
            C3D_DrawElements(GPU_TRIANGLES, int(indices.count), C3D_UNSIGNED_SHORT, g.vdat + indices.offset);
        }
        ++list_draws_;
        if (stats) {
            stats->draw_calls++;
            stats->char_draws++;
            stats->triangles += indices.count / 3;
            stats->char_triangles += indices.count / 3;
        }
    }
    if (clipped) endClip();
    C3D_AlphaTest(false, GPU_ALWAYS, 0);
    if (passes == 2) C3D_DepthTest(true, GPU_GREATER, GPU_WRITE_ALL);
}

}  // namespace ds
