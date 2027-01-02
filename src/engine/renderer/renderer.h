// PICA200 renderer (citro3d): one vertex shader, four fragment-combiner setups, state-sorted batches.
#pragma once

#include <3ds.h>
#include <citro3d.h>

#include <cstdint>
#include "geometry_allocation_trace.h"
#include "../platform/linear_memory_observer.h"

#include "../anim/character.h"
#include "../math3d.h"
#include "../scene/scene.h"
#include "fog_curve.h"
#include "foliage_sway.h"
#include "texture_flow.h"
#include "frame_pacing.h"
#include "render_debug.h"
#include "texture_cache.h"
#include "render_settings.h"
#include "screen_dither_3ds.h"
#include "stereo_view.h"
#include "picascale/dynamic_resolution.h"
#include "picascale/picascale_3ds.h"

namespace dsl {
struct LightZone;  // src/lighting/lighting_types.h
}  // namespace dsl

namespace ds {

class LightingSystem;  // src/lighting (optional source lighting); the engine only borrows it

enum class SceneDrawPass : uint8_t { All, Opaque, Transparent };

struct RenderStats {
    uint32_t draw_calls = 0;
    uint32_t triangles = 0;
    uint32_t vertices = 0;
    uint32_t texture_binds = 0;
    uint32_t matrix_uploads = 0;
    uint32_t state_changes = 0;
    uint32_t buffer_setups = 0;
    uint32_t char_draws = 0;
    uint32_t char_triangles = 0;
    uint32_t invalid_draws = 0;
};

// GPU copy of a character: vertex/index data in linear memory and its textures.
struct CharacterGpu {
    const CharacterData* data = nullptr;
    uint8_t* vdat = nullptr;
    C3D_Tex* textures = nullptr;
    uint8_t* tex_ok = nullptr;          // 1: loaded and owned here, 2: shared from a texture donor
    uint32_t gpu_bytes = 0;
};

class Renderer : public SceneBackend {
public:
    // rgb565: 16-bit colour buffer (half the fill/transfer bandwidth of RGBA8, slight banding).
    // source_tone: draw into an offscreen target and apply SourceTone in a final pass (ScreenDither).
    // upscale (optional, src/engine/renderer/picascale): render the world below native resolution and
    // reconstruct it on the GPU before the HUD. When it cannot be set up the renderer stays native and
    // picaScale() records why; init still succeeds.
    bool init(bool rgb565 = false, bool source_tone = false, const picascale::UpscaleConfig* upscale = nullptr);
    // PicaScale: one call per finished frame (dynamic resolution input; ignored when not dynamic).
    void observePicaScale(const picascale::FrameTiming& timing);
    const picascale::Telemetry& picaScale() const { return ps_tel_; }
    // The configuration in effect; with the upscaler off it still holds the configured resolution
    // choice, so a menu can turn it back on with the previous scale.
    const picascale::UpscaleConfig& picaScaleConfig() const { return ps_cfg_; }
    // Changes the upscaler at the next beginFrame (any time between frames, e.g. from the System menu).
    // Off releases the offscreen target when the source tone does not need it; turning it on again
    // allocates it (1 MiB VRAM) only when that much VRAM is free, otherwise picaScale() reports why.
    void setPicaScale(const picascale::UpscaleConfig& config) { ps_pending_ = config; ps_pending_set_ = true; }
    const picascale::DynamicResolution& dynamicResolution() const { return drs_; }
    void setSourceTone(const SourceTone& tone){tone_=gradeTone(tone.supported()?tone:SourceTone(),tone_grade_);}
    void setToneGrade(unsigned grade){if(grade<kToneGradeCount)tone_grade_=uint8_t(grade);}   // the player's contrast, from the next setSourceTone()
    unsigned toneGrade()const{return tone_grade_;}
    void shutdown();

    bool bindScene(const SceneData* scene, const char* texture_dir, const RenderSettings& settings);
    // Vertical field of view used from the next draw on (e.g. the active Camera API camera).
    void setFov(float fovy_deg) { settings_.fovy_deg = fovy_deg; }
    float fov() const { return settings_.fovy_deg; }
    const Mat4& lastWorldView()const{return last_world_view_;}
    float lastWorldFov()const{return last_world_fov_;}
    void unbindScene();

    // Returns the time (ms) spent blocked in C3D_FrameBegin waiting for the previous GPU frame/vsync.
    float beginFrame();
    // Frames per second, at most. catch_up: a frame that is late starts at once instead of at citro3d's next slot
    // (frame_pacing.h). Returns whether that is on: it needs a rate a 60 Hz screen divides into.
    bool setFrameRate(float fps, bool catch_up);
    void setStereoSlider(float slider) { stereo_half_=stereoHalfSeparation(slider); }
    float stereoHalf() const { return stereo_half_; }
    unsigned eyeCount() const { return stereo_half_>0 ? 2u : 1u; }
    // Finish the left eye without swapping the display and start the right one on the same render
    // target. With stereo overlap (the default) and room in the command buffer
    // (stereoRightEyeFits), the left eye's commands, its display transfer and the right eye's
    // clear are handed to the GX queue at once and the GPU draws the left eye while the CPU
    // submits the right one behind it in the same command buffer; nothing is waited for. Otherwise
    // the left eye is ended, the GPU is waited for and the right eye reuses the command buffer from
    // its start. Either way the right eye must not rewrite vertex data the left eye's draws read
    // (SurfaceEffects::setReplay). Returns the GPU wait in ms.
    float beginRightEye();
    void setStereoOverlap(bool on) { stereo_overlap_=on; }
    bool stereoOverlap() const { return stereo_overlap_; }
    // Right eyes since the last reset: started behind the running left eye, or after a GPU wait
    // (overlap off, no GX queue hook, or the command buffer too full).
    struct StereoSubmitStats { uint32_t overlapped=0, waited=0, full=0; };
    const StereoSubmitStats& stereoSubmitStats() const { return stereo_stats_; }
    void resetStereoSubmitStats() { stereo_stats_=StereoSubmitStats(); }
    // Share of the command buffer used since C3D_FrameBegin, 0..1. Unlike C3D_GetCmdBufUsage it
    // does not restart at splits, so an overlapped stereo frame reports both eyes.
    float cmdBufUsage() const;
    void drawScene(const Scene& scene, const DrawList& list, const Vec3& eye, float yaw, float pitch,
                   const float sh[3][4], RenderStats* stats);
    // Optional split lets characters/effects precede world transparency. All retains the old API.
    // Transparent adds counters; All/Opaque start a new RenderStats sample.
    void drawScene(const Scene& scene, const DrawList& list, const Mat4& view, const float sh[3][4], RenderStats* stats,
                   SceneDrawPass pass=SceneDrawPass::All);
    void endFrame();
    // Apply the source-tone pass before the upper HUD; idempotent, no-op without source tone.
    // endFrame also resolves when a caller has no HUD (e.g. the graphics preview).
    void finishWorld(RenderStats* stats=nullptr);

    // Characters (skinned on the PICA200). Draw after drawScene, before endFrame.
    // texture_donor (a loaded character, its directory donor_dir): a texture with the same entry
    // whose .t3x file holds the same bytes uses the donor's GPU texture (tex_ok 2) instead of a
    // second copy. The donor deletes it, so free this character first or together with the donor.
    // With or without a donor, a texture whose file is missing from `dir` is read from donor_dir.
    bool loadCharacter(const CharacterData& c, const char* dir, CharacterGpu* out,
                       const CharacterGpu* texture_donor = nullptr, const char* donor_dir = nullptr);
    // Same upload with the textures taken from memory (the .t3x files of a pack read in the background):
    // texture_data[i] / texture_bytes[i] hold the T3X of c.textures[i] (a null pointer or 0 bytes leaves that
    // texture unloaded, tex_ok 0). Reads no file and uses no donor; the memory is only read during the call.
    bool loadCharacter(const CharacterData& c, const uint8_t* const* texture_data, const uint32_t* texture_bytes,
                       uint32_t texture_count, CharacterGpu* out);
    // Vertices read straight into the memory the GPU draws from: allocCharacterVertices gives linear
    // memory (16-byte aligned, null when short) for c.vdat, and loadCharacterAdopting (the file
    // overload without a donor) keeps that block as the upload's instead of copying it, so freeCharacter
    // frees it. The block is the upload's whether it succeeds or not (freed on failure);
    // freeCharacterVertices frees one that never reached loadCharacterAdopting.
    uint8_t* allocCharacterVertices(uint32_t bytes);
    static void freeCharacterVertices(uint8_t* vertices);
    bool loadCharacterAdopting(const CharacterData& c, const char* dir, CharacterGpu* out);
    // An upload in parts, for a load spread over frames, and what the overloads above are made of: the vertices (a copy
    // of them, or with `adopt` c.vdat itself) and the tables, then each texture by itself, from `file` or, when that is
    // null, from `memory`. A texture that fails stays unloaded. The upload may be freed after any part.
    bool beginCharacterUpload(const CharacterData& c, CharacterGpu* out, bool adopt);
    bool importCharacterTexture(const CharacterData& c, uint32_t i, FILE* file, const uint8_t* memory,
                                uint32_t memory_bytes, CharacterGpu* out);
    void freeCharacter(CharacterGpu* g);
    // `skin` = per-bone skin matrices from evaluatePose; world = translate(pos) * rotateY(yaw).
    // disp_mask: NpcParam modelDispMask | 0x80000000 (0 = draw every part); parts are materials whose
    // reserved field holds 1 + mask bit.
    void drawCharacter(const CharacterGpu& g, const Mat34* skin, const Vec3& pos, float yaw, const Vec3& eye,
                       float cam_yaw, float cam_pitch, const float sh[3][4], CharacterDisplayMask disp_mask, RenderStats* stats);
    // Same with a full world matrix (translate * rotate * uniform scale), e.g. CharDrawItem::world.
    void drawCharacter(const CharacterGpu& g, const Mat34* skin, const Mat34& world, const Vec3& eye, float cam_yaw,
                       float cam_pitch, const float sh[3][4], CharacterDisplayMask disp_mask, RenderStats* stats);
    void drawCharacter(const CharacterGpu& g, const Mat34* skin, const Vec3& pos, float yaw, const Vec3& eye,
                       const Mat4& view, const float sh[3][4], CharacterDisplayMask disp_mask, RenderStats* stats);
    void drawCharacter(const CharacterGpu& g, const Mat34* skin, const Mat34& world, const Vec3& eye,
                       const Mat4& view, const float sh[3][4], CharacterDisplayMask disp_mask, RenderStats* stats);
    // Optional key light for the following drawCharacter calls (src/lighting): colour * max(0, n.L), added
    // to the SH per vertex. `dir` is world space, unit, towards the light. Without one (the default, or
    // after clearCharacterKeyLight) characters are lit exactly as before: SH only.
    void setCharacterKeyLight(const float dir[3], const float color[3]);
    void clearCharacterKeyLight();
    // How opaque the following drawCharacter calls are; 1 by default. Below 1 a character shows what is drawn before it.
    void setCharacterOpacity(float opacity) { character_opacity_ = opacity; }
    // The following drawCharacter calls show only the points p of the world with dot(plane.xyz, p) + plane.w >= 0, cut by
    // the GPU (its one user clipping plane, on for these draws alone). Holds until the next call; nullptr = none.
    void setCharacterClip(const float plane[4]);
    // Optional fog overrides (src/lighting): the world's (drawScene) and the characters' (drawCharacter;
    // nullptr: the world's). The pointers are read during the draws of this frame; the LUT is rebuilt only
    // when an override's revision changes. nullptr, nullptr = the renderer's own fog (RenderSettings).
    void setFogOverride(const FogOverride* world, const FogOverride* characters);
    // One point light on the map's surfaces (per vertex), such as the player's lamp: the characters' share of it is in
    // the light they are drawn with. Holds until the next call; nullptr = none.
    struct MapLamp {
        Vec3 at;
        float color[3];            // as the light zones' colours
        float fade_begin, fade_end;  // metres: full up to the first, gone at the second
    };
    void setMapLamp(const MapLamp* lamp) { lamp_lit_ = lamp != nullptr; if (lamp) lamp_ = *lamp; }
    // Optional DSL world-part bindings. Allocates/cache-builds once per map;
    // the caller retains LightingSystem until unbindScene/setWorldLighting(nullptr).
    bool setWorldLighting(const LightingSystem* lighting);
    void enableWorldLighting(bool enabled) { world_lighting_enabled_=enabled; }
    // Darkens the whole view towards black by `alpha` (0..1): draw last, before endFrame (death fade).
    void drawFade(float alpha);
    // Covers the top screen with a pre-rendered 240x400 image (ScreenImage layout: a 256x512 texture)
    // in place of the world, after beginFrame/beginRightEye. The image already holds final colours:
    // this eye's present pass skips the source tone. False: the image pass is unavailable.
    bool drawScreenImage(const C3D_Tex& image);
    // Waits for outstanding GPU work (empty frame) and releases deferred memory; used before shutdown.
    void waitIdle();
    // Between frames: waits until the GPU has finished the frames already handed to it, as
    // beginFrame and a texture copy outside a frame do; returns the wait in ms (0 without the
    // citro3d queue hook, see citro3d_queue_3ds.h).
    float waitGpu();
    // Opt-in early GPU start (config submit_split). citro3d hands a frame's commands to the GPU only
    // in C3D_FrameEnd, so the CPU submission and the GPU execution of one frame never overlap. With
    // draws > 0, the opaque world pass is split off every `draws` draw calls (at most
    // kMaxSubmitSplits times) and citro3d's GX queue is started at the first split, so the GPU draws
    // while the CPU still submits. The CPU data cache is flushed as C3D_FrameEnd(0) would flush it,
    // before the GPU starts and again before the rest of the frame. 0 (the default) keeps citro3d's
    // behaviour. Returns false and stays off when the queue is unavailable (see citro3d_queue_3ds.h)
    // or the screen dither is active. While on, C3D_GetDrawingTime covers only the work after
    // C3D_FrameEnd.
    static constexpr uint32_t kMaxSubmitSplits = 12;  // citro3d's GX queue holds 32 entries per frame
    bool setSubmitSplit(uint32_t draws);
    uint32_t submitSplit() const { return submit_split_draws_; }
    // World and character draws (drawScene, drawCharacter) write citro3d's own command words directly
    // (citro3d_fast_draw_3ds.h): same GPU commands, less ARM11 time. Only the first draw after a
    // program change still goes through citro3d.
    // 0 = always through citro3d. 1 = on. 2 = on, and every drawScene pass and drawCharacter call also
    // runs through citro3d first and compares the two command streams word for word and citro3d's state
    // after them (diagnostic, about twice the submit time; passes split by setSubmitSplit are not
    // compared; see fastSubmitStats). Only the 3DS executable with the reviewed citro3d archive has the shortcut:
    // returns the mode in effect (0 when unavailable).
    int setFastSubmit(int mode);
    int fastSubmit() const { return fast_submit_; }
    // Since setFastSubmit: world and character draws, how many took the shortcut, and (fast_submit=2)
    // the comparison (a pass is a drawScene pass or one character).
    struct FastSubmitStats {
        uint64_t draws = 0, fast_draws = 0, checked_words = 0;
        uint32_t checked_passes = 0, mismatched_passes = 0;
        uint32_t first_bad_pass = 0, first_bad_draw = 0, first_bad_word = 0;  // first mismatching pass (1-based)
        uint32_t first_bad_value[2] = {};                                     // citro3d's word, the shortcut's
        // citro3d state after the pass (Citro3dFastDraw::compareState): passes that differ, the first one
        uint32_t state_mismatched_passes = 0, first_state_pass = 0, first_state_offset = 0;
    };
    const FastSubmitStats& fastSubmitStats() const { return fast_stats_; }

    // SceneBackend
    void* allocGeometry(uint32_t size) override;
    bool geometryPendingRelease(uint32_t cell,int lod,uint32_t size) const override {
        if(!deferred_count_)return false;
        const bool waited=allocation_wait_trace_.observedThisOrPreviousFrame(cell,lod,allocation_frame_);
        if(waited)return false;
        return shouldDeferGeometry(size,deferred_count_,observeLinearMemory(),waited);
    }
    uint32_t geometryCapacity() const override {
        const auto memory=observeLinearMemory();
        return memory.complete?memory.largest:~uint32_t(0);
    }
    bool geometryReleaseBlocks(void* const* blobs,uint32_t count,uint32_t* blocks) const override {
        return observeLinearReleaseBlocks(blobs,count,blocks);
    }
    void freeGeometry(void* p) override;
    void geometryWritten(void* p, uint32_t size) override;
    void geometryEvent(ResourceOp op,uint32_t cell,int lod,void* p,uint32_t size) override;
    const ResourceTrace& resources()const{return resource_trace_;}
    bool acquireTexture(uint32_t index) override { return textures_.acquire(index); }
    void releaseTexture(uint32_t index) override { textures_.release(index); }
    bool texturePending(uint32_t index) const override { return textures_.importPending(index); }
    bool textureReady(uint32_t index) const override { return textures_.ready(index); }
    bool holdTexture(uint32_t index) override { return textures_.hold(index); }
    bool beginTextureRead(uint32_t index, TextureRead* read) override { return textures_.beginBackgroundRead(index, read); }
    void finishTextureRead(uint32_t index, bool ok, uint32_t bytes, bool used_fallback) override {
        (void)used_fallback;  // the cache never sets TextureRead::fallback
        textures_.finishBackgroundRead(index, ok, bytes);
    }

    TextureCache& textures() { return textures_; }
    const TextureCache& textures() const { return textures_; }
    uint32_t geometryBytes() const { return geometry_bytes_; }
    uint32_t geometryAllocFailures() const { return alloc_failures_; }
    const GeometryAllocationTrace& geometryFailures() const { return allocation_trace_; }
    const GeometryAllocationTrace& geometryWaits() const { return allocation_wait_trace_; }
    uint32_t geometryCapacitySkips() const { return capacity_skips_; }
    const RenderSettings& settings() const { return settings_; }
    const FogOverride* worldFogOverride()const{return fog_world_;}
    // Moves the wind in the plants on by `dt` seconds: once a frame, before the eyes are drawn; 0 while paused.
    void advanceSway(float dt) { sway_.advance(dt); flow_.advance(dt); }
    void setFog(bool on) { settings_.fog = on; }
    // Source cinematics film beyond the gameplay fog wall (owner 2026-12-09): far plane, wall and the
    // start of its ramp for the shot; the gameplay values put the bound settings back. Rebuilds the fog
    // LUTs, so call it between frames and only when the values change.
    void setViewRange(float zfar, float fog_far, float fog_wall_clear);
    // Development builds only. False means the build contains no diagnostic overrides.
    bool setDiagnostics(const RenderDebugSettings& settings);

private:
    // The rest of a file upload after beginCharacterUpload: every texture of `c`.
    void loadCharacterTextures(const CharacterData& c, const char* dir, CharacterGpu* out,
                               const CharacterGpu* texture_donor, const char* donor_dir);
    void setupTexEnv(int type);
    void setupAttribs(int vertex_format);
    void mapWorldDepth(bool decal);
    void drawSceneList(const Scene& scene, const DrawList& list, const Mat4& view, const float sh[3][4], RenderStats* stats,
                       SceneDrawPass pass, bool fast);
    void drawCharacterBatches(const CharacterGpu& g, uint32_t level, const Mat34* skin, const Mat34& world, const Mat4& view,
                              const float sh[3][4], CharacterDisplayMask disp_mask, RenderStats* stats, bool fast);
    // Runs draw(stats, shortcut allowed) as setFastSubmit asks. `bone_rows`: uniform registers of a skin
    // palette the pass writes past citro3d's storage (the comparison leaves them out).
    template <typename Draw>
    void submitPass(bool replayable, uint32_t bone_rows, RenderStats* stats, const Draw& draw);
    void setupFog();
    void bindFog(const FogOverride* o, C3D_FogLut* lut, uint32_t* built, const FogOverride** built_ptr, bool set_color);
    void flushDeferred();
    // Rebuilds the fallback and world fog LUTs from the current settings and drops the bound copies.
    void refreshFog();
    void splitSubmit();
    void rebuildWorldFog();
    uint32_t fallbackFogColor()const;
    static uint32_t packFogColor(const float color[3]);  // C3D_FogColor layout 0xBBGGRR
    void setupPicaScale(const picascale::UpscaleConfig& config);
    void applyPicaScale(const picascale::UpscaleConfig& config);
    void choosePicaScale();

    C3D_RenderTarget* target_ = nullptr;
    float stereo_half_=0;
    FramePacer pacer_;
    bool stereo_overlap_=true;
    StereoSubmitStats stereo_stats_;
    u32* frame_cmd_base_=nullptr;  // gpuCmdBuf after C3D_FrameBegin: the start of this frame's commands
    u32 frame_cmd_words_=0;        // gpuCmdBufSize there: the whole buffer
    void beginEye(bool right);
    DVLB_s* dvlb_ = nullptr;
    shaderProgram_s program_{};
    int loc_mvp_ = -1, loc_uv_ = -1, loc_sh_[3] = {-1, -1, -1};
    int loc_world_key_dir_=-1,loc_world_key_color_=-1,loc_sway_=-1,loc_flow_=-1;
    int loc_lamp_at_=-1,loc_lamp_scale_=-1,loc_lamp_color_=-1;
    MapLamp lamp_{};
    bool lamp_lit_=false;
    FoliageSway sway_;
    TextureFlow flow_;
    const LightingSystem* world_lighting_=nullptr;
    bool world_lighting_enabled_=true;
    const dsl::LightZone** world_zones_=nullptr;
    struct WorldFogCache { C3D_FogLut lut,background_lut; uint32_t color=0; bool active=false; };
    WorldFogCache* world_fogs_=nullptr;
    uint32_t world_fog_count_=0;
    DVLB_s* skin_dvlb_ = nullptr;
    shaderProgram_s skin_program_{};
    int sk_mvp_ = -1, sk_uv_ = -1, sk_sh_[3] = {-1, -1, -1}, sk_dqs_ = -1, sk_dqo_ = -1, sk_bones_ = -1;
    int sk_key_ = -1;
    C3D_FogLut fog_lut_;
    // lighting overrides (all off by default)
    bool has_key_ = false;
    float key_dir_[3] = {0, 0, 0}, key_color_[3] = {0, 0, 0};
    float character_opacity_ = 1;
    bool has_clip_ = false;
    float clip_plane_[4] = {};  // world space
    const FogOverride* fog_world_ = nullptr;
    const FogOverride* fog_chars_ = nullptr;
    C3D_FogLut fog_world_lut_, fog_chars_lut_;
    uint32_t fog_world_rev_ = 0, fog_chars_rev_ = 0;
    const FogOverride* fog_world_built_ = nullptr;
    const FogOverride* fog_chars_built_ = nullptr;
    bool fog_color_overridden_ = false;  // the GPU fog colour is an override's, not the scene's
    int16_t* fade_quad_ = nullptr;  // linear memory: 4 corners in clip space (short4)
    TextureCache textures_;
    const SceneData* scene_ = nullptr;
    RenderSettings settings_;
    bool fog_refresh_=true;  // set by bindScene: beginFrame rebuilds the fog LUTs once
#if DS_RENDER_DIAGNOSTICS
    RenderDebugSettings debug_;
#endif
    uint32_t geometry_bytes_ = 0;
    uint32_t alloc_failures_ = 0;
    uint32_t allocation_frame_ = 0;
    GeometryAllocationTrace allocation_trace_;
    GeometryAllocationTrace allocation_wait_trace_;
    uint32_t capacity_skips_=0;
    ResourceTrace resource_trace_;
    Mat4 last_world_view_{};
    float last_world_fov_=0;
    // Blobs freed by the scene while the GPU may still read the previous frame's command list;
    // released after C3D_FrameBegin has waited for the GPU.
    void** deferred_geometry_ = nullptr;   // capacity 2 * cell_count (each blob freed at most once per frame)
    uint32_t deferred_capacity_ = 0, deferred_count_ = 0;
    bool c3d_ready_ = false;
    uint32_t submit_split_draws_ = 0, submit_draws_ = 0;  // setSubmitSplit; draws since the last split
    uint8_t submit_splits_ = 0;                            // this frame
    bool submit_early_ = false;                            // this frame's GX queue is already running
    bool fast_layout_ok_ = false;                          // citro3d accepted by Citro3dFastDraw::verifyLayout
    int fast_submit_ = 0;                                  // setFastSubmit
    uint32_t fast_draws_ = 0, list_draws_ = 0;             // last pass or character: shortcut draws, all draws
    FastSubmitStats fast_stats_;
    bool rgb565_ = false;
    ScreenDither screen_dither_;
    ScreenImage screen_image_;
    bool screen_image_drawn_ = false;  // this eye shows a pre-rendered image: present it without tone
    SourceTone tone_;
    uint8_t tone_grade_ = kToneGradeDefault;
    bool tone_pass_ = false;           // the source-tone resolve was requested and is available
    // PicaScale (all inactive unless init received an enabled UpscaleConfig)
    picascale::UpscaleConfig ps_cfg_;
    picascale::ReconstructionPass ps_pass_;
    picascale::DynamicResolution drs_;
    picascale::Telemetry ps_tel_;
    picascale::Viewport frame_vp_;     // this frame's world viewport (native unless PicaScale scales it)
    bool eye_scaled_ = false;          // this eye draws the world below native size, offscreen
    uint32_t ps_frames_ = 0;           // frames chosen while active (cycle mode)
    uint32_t ps_cycle_index_ = 0;
    picascale::UpscaleConfig ps_pending_;  // setPicaScale, applied by the next beginFrame
    bool ps_pending_set_ = false;
    // PicaScale gave up its own offscreen target inside a frame; beginFrame releases it before the
    // next C3D_FrameBegin, because citro3d panics on C3D_RenderTargetDelete inside a frame.
    // IfStillOff: an intact target (Off), kept when a pending On needs it again.
    // Always: a failed setup, possibly half initialised, never reused.
    enum class TargetRelease : uint8_t { None, IfStillOff, Always };
    TargetRelease ps_release_target_ = TargetRelease::None;
};

}  // namespace ds
