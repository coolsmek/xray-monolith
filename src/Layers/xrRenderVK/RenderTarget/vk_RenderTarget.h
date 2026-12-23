#pragma once

#include "stdafx.h"
#include "../../xrEngine/render.h"
#include "vk_LayoutTransitions.h"
#include "../../xrRender/ResourceManager.h"
#include "../blender_combine.h"

class CRenderTarget : public IRender_Target
{
private:
    u32 dwWidth;
    u32 dwHeight;

public:
    // Core Render Targets
    ref_rt rt_Position;    // (x,y,z,?)
    ref_rt rt_Normal;      // (nx,ny,nz,hemi)
    ref_rt rt_Color;       // (r,g,b,specular-gloss)
    ref_rt rt_Accumulator; // (r,g,b,specular)
    ref_rt rt_Generic_0;   // post-process, intermediate
    ref_rt rt_Generic_1;   // post-process, intermediate
    ref_rt rt_GammaScratch; // NEW: snapshot of composited swapchain image, input to gamma-correct pass
    ref_rt rt_ui_pda;
    ref_rt rt_secondVP;
    ref_rt rt_Bloom_1;     // 256x256 bloom/luminance source & final blurred bloom
    ref_rt rt_Bloom_2;     // 256x256 bloom ping-pong intermediate
    ref_rt rt_LUM_64;      // 64x64 luminance downsample
    ref_rt rt_LUM_8;       // 8x8 luminance downsample
    ref_rt rt_LUM_pool[2]; // 1x1xFP32 ping-pong exposure results

    // Luminance texture aliases ($user$tonemap_src / $user$tonemap)
    ref_texture t_LUM_src;
    ref_texture t_LUM_dest;

    // smap
    ref_rt rt_smap_surf;
    ref_rt rt_smap_depth;
    ref_rt rt_smap_depth_minmax; // dummy for phase_combine

    // Increment 17F: per-cascade cached static shadow-map depth RTs (lazily allocated)
    ref_rt rt_smap_static_cache[CHW::VK_SMAP_MAX_CASCADES];
    struct SunCascadeStaticCache
    {
        bool        valid            = false;
        Fmatrix     xform            = Fidentity;
        float       bias             = 0.f;
        Fvector     cam_pos          = { 0.f, 0.f, 0.f };
        Fvector     L_dir            = { 0.f, -1.f, 0.f };
        float       size             = 0.f;
        float       z_far            = 0.f;
        float       dist             = 0.f;
        const void* outdoor_sector   = nullptr;
    };
    SunCascadeStaticCache m_sunStaticCache[CHW::VK_SMAP_MAX_CASCADES];
    u32                   m_sunStaticCacheRebuildFrame = 0;

    // dummy textures
    ref_texture t_dummy_material;
    ref_texture t_dummy_sunmask;
    VkTexture2DWrapper* m_material_lut_wrapper;

    // Hardware depth buffer (backed by HW.m_vkDepthImage / m_vkDepthView).
    // Owned by CHW — CRenderTarget only wraps the handles.
    VkDSVWrapper pZB;

    // Shadow-map depth DSV (backed by rt_smap_depth's image/view).
    // Set once rt_smap_depth.create() is called.
    VkDSVWrapper rt_smap_dsv;

    // Track active dynamic rendering pass state
    bool m_bRenderingPassActive;
    uint32_t m_activeRendertargetsCount;
    uint32_t m_lastSwapchainClearFrame;
    u32      dwAccumulatorClearMark;
    u32      dwLightMarkerID;

    // ── Combine pass resources ────────────────────────────────────────────
    ref_shader  s_combine;  // blender_combine E[0]=combine_1, E[1]=combine_2_AA, E[2]=combine_2_NAA
    ref_geom    g_combine;  // FVF::TL fullscreen quad (RCache dynamic VB + QuadIB)
    ref_geom    g_combine_cuboid; // 3D cascade frustum cuboid (POSITION0 float4)
    ref_geom    g_aa_AA;    // v_aa fullscreen quad for combine_2 (AA/NAA + bloom + tonemap)
    Fmatrix     Matrix_previous;

    // ── Luminance / tonemap & bloom resources ─────────────────────────────
    ref_shader  s_bloom;
    ref_shader  s_luminance;
    ref_geom    g_bloom_build;
    ref_geom    g_bloom_filter;
    float       f_bloom_factor;
    float       f_luminance_adapt;
    bool        m_bLumPoolInitialized;

    // ── Accumulation pass resources ────────────────────────────────────────
    IBlender*   b_accum_point;
    IBlender*   b_accum_spot;
    ref_shader  s_accum_direct;
    ref_shader  s_accum_mask;
    ref_shader  s_accum_point;
    ref_shader  s_accum_spot;
    ref_shader  s_occq;

    ID3DVertexBuffer* g_accum_point_vb;
    ID3DIndexBuffer*  g_accum_point_ib;
    ref_geom          g_accum_point;

    ID3DVertexBuffer* g_accum_spot_vb;
    ID3DIndexBuffer*  g_accum_spot_ib;
    ref_geom          g_accum_spot;

    ID3DVertexBuffer* g_accum_omnip_vb;
    ID3DIndexBuffer*  g_accum_omnip_ib;
    ref_geom          g_accum_omnipart;

    // Optional atlas sub-rect viewport/scissor override (used by phase_smap_spot).
    // Honored by u_setrt() and vk_EnsureRenderPassActive(), cleared on pass switches.
    bool        m_bViewportOverride;
    VkViewport  m_overrideViewport;
    VkRect2D    m_overrideScissor;

    void accum_point_geom_create();
    void accum_point_geom_destroy();
    void accum_spot_geom_create();
    void accum_spot_geom_destroy();
    void accum_omnip_geom_create();
    void accum_omnip_geom_destroy();

    CRenderTarget();
    virtual ~CRenderTarget();

    void reset_begin();
    void reset_end();

    virtual u32 get_width() { return dwWidth; }
    virtual u32 get_height() { return dwHeight; }

    // ── Pass begin/end helpers ────────────────────────────────────────────
    // Clear G-Buffer (Position, Normal, Color) + HW depth at the start of the frame
    void phase_scene_prepare();
    // Bind G-Buffer (Position, Normal, Color) + HW depth; open rendering pass.
    void phase_scene_begin(VkRenderingFlags flags = 0);
    // End G-Buffer pass; transition rt_Position/Normal/Color → SHADER_READ_ONLY.
    void phase_scene_end();
    // Depth/stencil-only pass for light bounding-volume occlusion queries.
    void phase_occq();
    // Compute 1x1 dynamic eye-adaptation exposure (rt_LUM_pool) and blurred bloom (rt_Bloom_1).
    void phase_bloom_vk(VkCommandBuffer cmd);
    // Run combine_1, forward rendering, bloom/luminance, combine_2 -> rt_Color, and blit to swapchain.
    void phase_combine(VkCommandBuffer cmd, VkImage swapchainImage, VkImageView swapchainView);

    // ── Gamma / Brightness / Contrast (software post-process; VK has no hw gamma ramp) ──
    ref_shader s_gamma_correct;
    float      m_fGamma      = 1.f;
    float      m_fBrightness = 1.f;
    float      m_fContrast   = 1.f;

    void phase_gamma_correct(VkCommandBuffer cmd, VkImage swapchainImage);

    // ── u_setrt ───────────────────────────────────────────────────────────
    void u_setrt(const ref_rt& _1, const ref_rt& _2, const ref_rt& _3, ID3DDepthStencilView* zb, VkRenderingFlags flags = 0);
    void u_setrt(u32 W, u32 H, ID3DRenderTargetView* _1, ID3DRenderTargetView* _2, ID3DRenderTargetView* _3, ID3DDepthStencilView* zb, VkRenderingFlags flags = 0);

    // ── Lighting accumulator (Phase 4 stubs — real shaders in Phase 5) ───
    void accum_direct(u32 sub_phase);
    void accum_point(class light* L);
    void accum_spot(class light* L);
    void accum_reflected(class light* L) {}

    // ── Phase 5 / Increment 18 — point/spot lights & shadow maps ────────
    void reset_light_marker(bool bResetStencil = false);
    void increment_light_marker();
    void phase_smap_spot_clear();
    void phase_smap_spot(class light* L);
    void phase_smap_spot_begin_secondary();
    void phase_smap_spot_tsh(class light* /*L*/)                    {}
    void accum_volumetric_lv(class light* /*L*/)                    {}
    void accum_volumetric(class light* /*L*/)                       {}
    void phase_smap_direct_tsh(class light* /*L*/, u32 /*phase*/)   {}
    void phase_smap_direct(class light* L, u32 sub_phase, VkRenderingFlags flags = 0);
    // MT shadow: close the SECONDARY-contents smap pass after vkCmdExecuteCommands.
    // Any later primary draw (grass, tsh) lazily reopens it inline with LOAD.
    void phase_smap_direct_end_secondary();
    // Increment 17F: cached static shadow map copy / load / resume-for-dynamic helpers
    void phase_smap_copy_to_cache(u32 cascade_ind);
    void phase_smap_load_from_cache(u32 cascade_ind);
    void phase_smap_direct_resume(VkRenderingFlags flags = 0);
    void phase_accumulator();
    void accum_direct_cascade(u32 sub_phase, const Fmatrix& xf, const Fmatrix& xfPrev, float bias);
    void accum_direct_blend();
    void accum_direct_finalize();

    void draw_volume(class light* L);
    BOOL enable_scissor(class light* /*L*/)                         { return FALSE; }
    void enable_dbt_bounds(class light* /*L*/)                      {}
    void u_compute_texgen_screen(Fmatrix& m_Texgen);
    void u_compute_texgen_jitter(Fmatrix& m_Texgen_J);
    bool need_to_render_sunshafts()                                 { return false; }

    // Virtual stub overrides from IRender_Target
    virtual void set_blur(float f) {}
    virtual void set_gray(float f) {}
    virtual void set_duality_h(float f) {}
    virtual void set_duality_v(float f) {}
    virtual void set_noise(float f) {}
    virtual void set_noise_scale(float f) {}
    virtual void set_noise_fps(float f) {}
    virtual void set_color_base(u32 f) {}
    virtual void set_color_gray(u32 f) {}
    virtual void set_color_add(const Fvector& f) {}
    virtual void set_cm_imfluence(float f) {}
    virtual void set_cm_interpolate(float f) {}
    virtual void set_cm_textures(const shared_str& tex0, const shared_str& tex1) {}
};
