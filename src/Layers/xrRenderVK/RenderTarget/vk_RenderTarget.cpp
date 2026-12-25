#include "stdafx.h"
#include "vk_RenderTarget.h"
#include "../r2_types.h"
#include "../../xrRender/FVF.h"
#include "../../../xrEngine/igame_persistent.h"
#include "../../../xrEngine/environment.h"
#include "../../xrRender/LightTrack.h"
#include "../blender_light_direct.h"
#include "../blender_light_mask.h"
#include "../blender_light_occq.h"
#include "../blender_light_point.h"
#include "../blender_light_spot.h"
#include "../../xrRender/du_sphere.h"
#include "../../xrRender/du_cone.h"
#include "../../xrRender/du_sphere_part.h"
#include "../../xrRender/dxRenderDeviceRender.h"
#include "../Resources/vk_Texture.h"
#include "../Resources/vk_ResourceManager.h"
#include "../blender_gamma_correct.h"
#include "../blender_bloom_build.h"
#include "../blender_luminance.h"
#include "../../xrRender/xrRender_console.h" // ps_r2_img_exposure / ps_r2_img_gamma / ps_r2_img_saturation
extern ENGINE_API float psHUD_FOV;

VkSampler g_smp_nofilter     = VK_NULL_HANDLE;
VkSampler g_smp_linear       = VK_NULL_HANDLE;
VkSampler g_smp_linear_clamp = VK_NULL_HANDLE;
VkSampler g_smp_rtlinear     = VK_NULL_HANDLE;
VkSampler g_smp_base         = VK_NULL_HANDLE;
VkSampler g_smp_base_clamp   = VK_NULL_HANDLE;
VkSampler g_smp_material     = VK_NULL_HANDLE;
VkSampler g_smp_smap         = VK_NULL_HANDLE;
VkSampler g_smp_jitter       = VK_NULL_HANDLE;
VkSampler g_smp_point        = VK_NULL_HANDLE;

static VkSampler CreateSamplerVK(VkFilter filter,
                                 VkSamplerAddressMode addrUV,
                                 VkSamplerAddressMode addrW,
                                 VkSamplerMipmapMode mipMode,
                                 float maxLod,
                                 bool compare = false,
                                 bool aniso = false)
{
    VkSamplerCreateInfo ci{};
    ci.sType        = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    ci.magFilter    = filter;
    ci.minFilter    = filter;
    ci.mipmapMode   = mipMode;
    ci.addressModeU = addrUV;
    ci.addressModeV = addrUV;
    ci.addressModeW = addrW;
    ci.minLod       = 0.0f;
    ci.maxLod       = maxLod;
    if (compare)
    {
        ci.compareEnable = VK_TRUE;
        ci.compareOp     = VK_COMPARE_OP_LESS_OR_EQUAL;
        ci.borderColor   = VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE;
    }
    else
    {
        ci.borderColor   = VK_BORDER_COLOR_INT_OPAQUE_BLACK;
        if (aniso && HW.m_vkPhysDevice != VK_NULL_HANDLE)
        {
            VkPhysicalDeviceProperties devProps{};
            vkGetPhysicalDeviceProperties(HW.m_vkPhysDevice, &devProps);
            if (devProps.limits.maxSamplerAnisotropy > 1.0f)
            {
                ci.anisotropyEnable = VK_TRUE;
                ci.maxAnisotropy    = devProps.limits.maxSamplerAnisotropy;
            }
        }
    }
    VkSampler s = VK_NULL_HANDLE;
    vkCreateSampler(HW.m_vkDevice, &ci, nullptr, &s);
    return s;
}

// Helper: current per-frame command buffer.
// In tool mode Spherical passes the command buffer via preRenderCallback;
// XrRenderVK_RenderSceneTool stores it in HW.m_vkToolCmd before calling phases.
static inline VkCommandBuffer GetFrameCmd()
{
    if (HW.m_bToolMode)
        return HW.m_vkToolCmd;
    const uint32_t slot = HW.m_vkCurrentFrame % CHW::MAX_FRAMES_IN_FLIGHT;
    return HW.m_vkCmdBuffers[slot];
}

CRenderTarget::CRenderTarget()
{
    dwWidth = Device.dwWidth;
    dwHeight = Device.dwHeight;

    m_bRenderingPassActive     = false;
    m_activeRendertargetsCount = 0;
    m_lastSwapchainClearFrame  = ~0u;
    dwAccumulatorClearMark     = u32(-1);
    dwLightMarkerID            = 5;
    f_bloom_factor             = 0.5f;
    f_luminance_adapt          = 0.5f;
    m_bLumPoolInitialized      = false;
    b_accum_point              = nullptr;
    b_accum_spot               = nullptr;
    g_accum_point_vb           = nullptr;
    g_accum_point_ib           = nullptr;
    g_accum_spot_vb            = nullptr;
    g_accum_spot_ib            = nullptr;
    g_accum_omnip_vb           = nullptr;
    g_accum_omnip_ib           = nullptr;
    m_bViewportOverride        = false;
    ZeroMemory(&m_overrideViewport, sizeof(m_overrideViewport));
    ZeroMemory(&m_overrideScissor,  sizeof(m_overrideScissor));
    Matrix_previous.identity();

    Msg("* [RT] creating render targets %dx%d", dwWidth, dwHeight);

    rt_Position.create  (r2_RT_P,        dwWidth, dwHeight, D3DFMT_A16B16G16R16F);
    rt_Normal.create    (r2_RT_N,        dwWidth, dwHeight, D3DFMT_A16B16G16R16F);
    rt_Color.create     (r2_RT_albedo,   dwWidth, dwHeight, D3DFMT_A8R8G8B8);
    rt_Accumulator.create(r2_RT_accum,   dwWidth, dwHeight, D3DFMT_A16B16G16R16F);

    rt_Generic_0.create(r2_RT_generic0,  dwWidth, dwHeight, D3DFMT_A8R8G8B8);
    rt_Generic_1.create(r2_RT_generic1,  dwWidth, dwHeight, D3DFMT_A8R8G8B8);
    rt_GammaScratch.create("$user$gamma_scratch", dwWidth, dwHeight, D3DFMT_A8R8G8B8); // NEW
    rt_ui_pda.create(r2_RT_ui, dwWidth, dwHeight, D3DFMT_A8R8G8B8);
    rt_secondVP.create("rt_secondVP", dwWidth, dwHeight, D3DFMT_A8R8G8B8);

    // Bloom & luminance adaptation targets (matches R4 creation)
    rt_Bloom_1.create(r2_RT_bloom1, BLOOM_size_X, BLOOM_size_Y, D3DFMT_A8R8G8B8);
    rt_Bloom_2.create(r2_RT_bloom2, BLOOM_size_X, BLOOM_size_Y, D3DFMT_A8R8G8B8);
    rt_LUM_64.create(r2_RT_luminance_t64, 64, 64, D3DFMT_A16B16G16R16F);
    rt_LUM_8.create(r2_RT_luminance_t8, 8, 8, D3DFMT_A16B16G16R16F);
    t_LUM_src.create(r2_RT_luminance_src);
    t_LUM_dest.create(r2_RT_luminance_cur);
    for (int it = 0; it < 2; ++it)
    {
        string64 rtName;
        xr_sprintf(rtName, "%s_%d", r2_RT_luminance_pool, it);
        rt_LUM_pool[it].create(rtName, 1, 1, D3DFMT_R32F);
    }

    const u32 smap_size = RImplementation.o.smapsize ? (u32)RImplementation.o.smapsize : 2048u;
    rt_smap_surf.create (r2_RT_smap_surf,  smap_size, smap_size, D3DFMT_R32F);
    rt_smap_depth.create(r2_RT_smap_depth, smap_size, smap_size, D3DFMT_D24X8);
    rt_smap_depth_minmax.create(r2_RT_smap_depth_minmax, 4, 4, D3DFMT_R32F);

    t_dummy_material = dxRenderDeviceRender::Instance().Resources->_CreateTexture(r2_material);
    t_dummy_sunmask = dxRenderDeviceRender::Instance().Resources->_CreateTexture("sunmask");

    m_material_lut_wrapper = new VkTexture2DWrapper();
    if (vk_CreateMaterialLUT(*m_material_lut_wrapper) == VK_SUCCESS)
    {
        t_dummy_material->surface_set(m_material_lut_wrapper);
    }

    // Standard DX10/11 named samplers (matching Blender_Recorder_R3.cpp::r_dx10Sampler)
    g_smp_nofilter     = CreateSamplerVK(VK_FILTER_NEAREST, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,   VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,   VK_SAMPLER_MIPMAP_MODE_NEAREST, 0.0f);
    g_smp_rtlinear     = CreateSamplerVK(VK_FILTER_LINEAR,  VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,   VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,   VK_SAMPLER_MIPMAP_MODE_NEAREST, 0.0f);
    g_smp_linear       = CreateSamplerVK(VK_FILTER_LINEAR,  VK_SAMPLER_ADDRESS_MODE_REPEAT,          VK_SAMPLER_ADDRESS_MODE_REPEAT,          VK_SAMPLER_MIPMAP_MODE_LINEAR,  VK_LOD_CLAMP_NONE);
    g_smp_linear_clamp = CreateSamplerVK(VK_FILTER_LINEAR,  VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,   VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,   VK_SAMPLER_MIPMAP_MODE_LINEAR,  VK_LOD_CLAMP_NONE);
    g_smp_base         = CreateSamplerVK(VK_FILTER_LINEAR,  VK_SAMPLER_ADDRESS_MODE_REPEAT,          VK_SAMPLER_ADDRESS_MODE_REPEAT,          VK_SAMPLER_MIPMAP_MODE_LINEAR,  VK_LOD_CLAMP_NONE, false, true);
    g_smp_base_clamp   = CreateSamplerVK(VK_FILTER_LINEAR,  VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,   VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,   VK_SAMPLER_MIPMAP_MODE_LINEAR,  VK_LOD_CLAMP_NONE, false, true);
    g_smp_material     = CreateSamplerVK(VK_FILTER_LINEAR,  VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,   VK_SAMPLER_ADDRESS_MODE_REPEAT,          VK_SAMPLER_MIPMAP_MODE_NEAREST, 0.0f);
    g_smp_smap         = CreateSamplerVK(VK_FILTER_LINEAR,  VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER, VK_SAMPLER_MIPMAP_MODE_NEAREST, 0.0f, true);
    g_smp_jitter       = CreateSamplerVK(VK_FILTER_NEAREST, VK_SAMPLER_ADDRESS_MODE_REPEAT,          VK_SAMPLER_ADDRESS_MODE_REPEAT,          VK_SAMPLER_MIPMAP_MODE_NEAREST, 0.0f);
    g_smp_point        = CreateSamplerVK(VK_FILTER_NEAREST, VK_SAMPLER_ADDRESS_MODE_REPEAT,          VK_SAMPLER_ADDRESS_MODE_REPEAT,          VK_SAMPLER_MIPMAP_MODE_NEAREST, VK_LOD_CLAMP_NONE);

    Msg("* [RT] render targets created, setting up depth buffer");

    pZB.image         = HW.m_vkDepthImage;
    pZB.view          = HW.m_vkDepthView;
    pZB.format        = HW.m_vkDepthFormat;
    pZB.currentLayout = VK_IMAGE_LAYOUT_UNDEFINED;

    if (rt_smap_depth && rt_smap_depth->pZRT)
    {
        rt_smap_dsv.image         = rt_smap_depth->pZRT->image;
        rt_smap_dsv.view          = rt_smap_depth->pZRT->view;
        rt_smap_dsv.format        = static_cast<VkDSVWrapper*>(rt_smap_depth->pZRT)->format;
        rt_smap_dsv.currentLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    }

    Msg("* [RT] creating s_combine shader");
    {
        CBlender_combine b_combine;
        s_combine.create(&b_combine, "r2\\combine");
    }
    Msg("* [RT] creating s_gamma_correct shader");
    {
        CBlender_gamma_correct b_gamma_correct;
        s_gamma_correct.create(&b_gamma_correct, "r2\\gamma_correct");
    }
    Msg("* [RT] s_combine created, creating s_accum_direct");
    {
        CBlender_accum_direct b_accum_direct;
        s_accum_direct.create(&b_accum_direct, "r2\\accum_direct_cascade");
    }
    Msg("* [RT] creating s_accum_mask");
    {
        CBlender_accum_direct_mask b_accum_mask;
        s_accum_mask.create(&b_accum_mask, "r3\\accum_mask");
    }
    Msg("* [RT] creating s_accum_point & s_accum_spot");
    b_accum_point = xr_new<CBlender_accum_point>();
    b_accum_spot  = xr_new<CBlender_accum_spot>();
    s_accum_point.create(b_accum_point, "r2\\accum_point_s");
    s_accum_spot.create(b_accum_spot, "r2\\accum_spot_s", "lights\\lights_spot01");
    accum_point_geom_create();
    g_accum_point.create(D3DFVF_XYZ, g_accum_point_vb, g_accum_point_ib);
    accum_spot_geom_create();
    g_accum_spot.create(D3DFVF_XYZ, g_accum_spot_vb, g_accum_spot_ib);
    accum_omnip_geom_create();
    g_accum_omnipart.create(D3DFVF_XYZ, g_accum_omnip_vb, g_accum_omnip_ib);
    Msg("* [RT] creating s_occq");
    {
        CBlender_light_occq b_occq;
        s_occq.create(&b_occq, "r2\\occq");
    }
    Msg("* [RT] creating s_bloom & s_luminance");
    {
        CBlender_bloom_build b_bloom;
        s_bloom.create(&b_bloom, "r2\\bloom");
    }
    {
        CBlender_luminance b_luminance;
        s_luminance.create(&b_luminance, "r2\\luminance");
    }
    Msg("* [RT] s_accum_direct created, creating g_combine geometry");
    g_combine.create(FVF::F_TL, RCache.Vertex.Buffer(), RCache.QuadIB);
    {
        static D3DVERTEXELEMENT9 dwDecl[] =
        {
            {0, 0, D3DDECLTYPE_FLOAT4, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_POSITION, 0},
            D3DDECL_END()
        };
        g_combine_cuboid.create(dwDecl, RCache.Vertex.Buffer(), RCache.Index.Buffer());
    }
    g_bloom_build.create(
        D3DFVF_XYZRHW | D3DFVF_TEX4 |
        D3DFVF_TEXCOORDSIZE2(0) | D3DFVF_TEXCOORDSIZE2(1) |
        D3DFVF_TEXCOORDSIZE2(2) | D3DFVF_TEXCOORDSIZE2(3),
        RCache.Vertex.Buffer(), RCache.QuadIB);
    g_bloom_filter.create(
        D3DFVF_XYZRHW | D3DFVF_TEX8 |
        D3DFVF_TEXCOORDSIZE4(0) | D3DFVF_TEXCOORDSIZE4(1) |
        D3DFVF_TEXCOORDSIZE4(2) | D3DFVF_TEXCOORDSIZE4(3) |
        D3DFVF_TEXCOORDSIZE4(4) | D3DFVF_TEXCOORDSIZE4(5) |
        D3DFVF_TEXCOORDSIZE4(6) | D3DFVF_TEXCOORDSIZE4(7),
        RCache.Vertex.Buffer(), RCache.QuadIB);
    {
        u32 fvf_aa_AA = D3DFVF_XYZRHW | D3DFVF_TEX7 |
            D3DFVF_TEXCOORDSIZE2(0) | D3DFVF_TEXCOORDSIZE2(1) |
            D3DFVF_TEXCOORDSIZE2(2) | D3DFVF_TEXCOORDSIZE2(3) |
            D3DFVF_TEXCOORDSIZE2(4) | D3DFVF_TEXCOORDSIZE4(5) |
            D3DFVF_TEXCOORDSIZE4(6);
        g_aa_AA.create(fvf_aa_AA, RCache.Vertex.Buffer(), RCache.QuadIB);
    }
    Msg("* [RT] constructor done");
}

CRenderTarget::~CRenderTarget()
{
    g_accum_point.destroy();
    g_accum_spot.destroy();
    g_accum_omnipart.destroy();
    accum_point_geom_destroy();
    accum_spot_geom_destroy();
    accum_omnip_geom_destroy();
    s_accum_point.destroy();
    s_accum_spot.destroy();
    xr_delete(b_accum_point);
    xr_delete(b_accum_spot);

    if (t_LUM_src)  t_LUM_src->surface_set(nullptr);
    if (t_LUM_dest) t_LUM_dest->surface_set(nullptr);
    t_LUM_src.destroy();
    t_LUM_dest.destroy();

    rt_Bloom_1.destroy();
    rt_Bloom_2.destroy();
    rt_LUM_64.destroy();
    rt_LUM_8.destroy();
    rt_LUM_pool[0].destroy();
    rt_LUM_pool[1].destroy();

    rt_Position.destroy();
    rt_Normal.destroy();
    rt_Color.destroy();
    rt_Accumulator.destroy();
    rt_Generic_0.destroy();
    rt_Generic_1.destroy();
    rt_GammaScratch.destroy();
    rt_ui_pda.destroy();
    rt_secondVP.destroy();
    rt_smap_surf.destroy();
    rt_smap_depth.destroy();
    rt_smap_depth_minmax.destroy();
    for (u32 i = 0; i < CHW::VK_SMAP_MAX_CASCADES; ++i)
    {
        rt_smap_static_cache[i].destroy();
        m_sunStaticCache[i].valid = false;
    }

    if (t_dummy_material) t_dummy_material->surface_set(0);
    if (t_dummy_sunmask) t_dummy_sunmask->surface_set(0);
    if (m_material_lut_wrapper) {
        vk_DestroyTexture2D(*m_material_lut_wrapper);
        delete m_material_lut_wrapper;
    }

    if (g_smp_nofilter)     { vkDestroySampler(HW.m_vkDevice, g_smp_nofilter,     nullptr); g_smp_nofilter     = VK_NULL_HANDLE; }
    if (g_smp_linear)       { vkDestroySampler(HW.m_vkDevice, g_smp_linear,       nullptr); g_smp_linear       = VK_NULL_HANDLE; }
    if (g_smp_linear_clamp) { vkDestroySampler(HW.m_vkDevice, g_smp_linear_clamp, nullptr); g_smp_linear_clamp = VK_NULL_HANDLE; }
    if (g_smp_rtlinear)     { vkDestroySampler(HW.m_vkDevice, g_smp_rtlinear,     nullptr); g_smp_rtlinear     = VK_NULL_HANDLE; }
    if (g_smp_base)         { vkDestroySampler(HW.m_vkDevice, g_smp_base,         nullptr); g_smp_base         = VK_NULL_HANDLE; }
    if (g_smp_base_clamp)   { vkDestroySampler(HW.m_vkDevice, g_smp_base_clamp,   nullptr); g_smp_base_clamp   = VK_NULL_HANDLE; }
    if (g_smp_material)     { vkDestroySampler(HW.m_vkDevice, g_smp_material,     nullptr); g_smp_material     = VK_NULL_HANDLE; }
    if (g_smp_smap)         { vkDestroySampler(HW.m_vkDevice, g_smp_smap,         nullptr); g_smp_smap         = VK_NULL_HANDLE; }
    if (g_smp_jitter)       { vkDestroySampler(HW.m_vkDevice, g_smp_jitter,       nullptr); g_smp_jitter       = VK_NULL_HANDLE; }
    if (g_smp_point)        { vkDestroySampler(HW.m_vkDevice, g_smp_point,        nullptr); g_smp_point        = VK_NULL_HANDLE; }

    // pZB and rt_smap_dsv are non-owning wrappers — do NOT destroy here.
}

void CRenderTarget::reset_begin()
{
    // Normally destroy RTs here. For now, rely on Target recreation or
    // leave them alone since they are screen-sized and might be recreated
    // inside their own logic if dwWidth/dwHeight change.
}

void CRenderTarget::reset_end()
{
    // Refresh the hardware depth buffer handle which was recreated by CHW::Reset
    pZB.image         = HW.m_vkDepthImage;
    pZB.view          = HW.m_vkDepthView;
    pZB.currentLayout = VK_IMAGE_LAYOUT_UNDEFINED;
}

// ─────────────────────────────────────────────────────────────────────────────
// u_setrt — bind render targets and begin a VkCmdBeginRendering pass
// ─────────────────────────────────────────────────────────────────────────────
void CRenderTarget::u_setrt(const ref_rt& _1, const ref_rt& _2, const ref_rt& _3, ID3DDepthStencilView* zb, VkRenderingFlags flags)
{
    const u32 targetW = _1 ? _1->dwWidth  : dwWidth;
    const u32 targetH = _1 ? _1->dwHeight : dwHeight;
    u_setrt(targetW, targetH,
        _1 ? _1->pRT : nullptr,
        _2 ? _2->pRT : nullptr,
        _3 ? _3->pRT : nullptr,
        zb, flags);
}

void CRenderTarget::u_setrt(u32 W, u32 H, ID3DRenderTargetView* _1, ID3DRenderTargetView* _2, ID3DRenderTargetView* _3, ID3DDepthStencilView* zb, VkRenderingFlags flags)
{
    VkCommandBuffer cmd = GetFrameCmd();

    // End previous rendering pass if active
    if (m_bRenderingPassActive)
    {
        vkCmdEndRendering(cmd);
        m_bRenderingPassActive = false;
    }

    if (!_1 && !zb) return;

    // Sync RCache so pipeline hashes get the correct formats
    RCache.set_RT(_1, 0);
    RCache.set_RT(_2, 1);
    RCache.set_RT(_3, 2);
    RCache.set_RT(nullptr, 3);
    RCache.set_ZB(zb);

    uint32_t rtCount = 0;
    VkRenderingAttachmentInfo colorAttachments[3]{};
    
    // Batch barriers
    VkImageMemoryBarrier barriers[4]{};
    uint32_t barrierCount = 0;
    
    auto buildBarrier = [&](VkImage image, VkImageAspectFlags aspect, VkImageLayout oldLayout, VkImageLayout newLayout, VkAccessFlags2 srcAccess, VkAccessFlags2 dstAccess) {
        VkImageMemoryBarrier& b = barriers[barrierCount++];
        b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        b.pNext = nullptr;
        b.srcAccessMask = (VkAccessFlags)srcAccess;
        b.dstAccessMask = (VkAccessFlags)dstAccess;
        b.oldLayout = oldLayout;
        b.newLayout = newLayout;
        b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.image = image;
        b.subresourceRange.aspectMask = aspect;
        b.subresourceRange.baseMipLevel = 0;
        b.subresourceRange.levelCount = 1;
        b.subresourceRange.baseArrayLayer = 0;
        b.subresourceRange.layerCount = VK_REMAINING_ARRAY_LAYERS;
    };

    auto setupColorAttachment = [&](ID3DRenderTargetView* rtv, uint32_t index) {
        if (!rtv) return;

        VkImageLayout oldLayout = rtv->currentLayout;

        if (rtv->currentLayout != VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL) {
            buildBarrier(rtv->image, VK_IMAGE_ASPECT_COLOR_BIT,
                rtv->currentLayout, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                VK_ACCESS_2_NONE, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
            rtv->currentLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        }

        colorAttachments[index].sType       = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
        colorAttachments[index].imageView   = rtv->view;
        colorAttachments[index].imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        colorAttachments[index].loadOp      = (oldLayout == VK_IMAGE_LAYOUT_UNDEFINED)
                                              ? VK_ATTACHMENT_LOAD_OP_CLEAR
                                              : VK_ATTACHMENT_LOAD_OP_LOAD;
        colorAttachments[index].storeOp     = VK_ATTACHMENT_STORE_OP_STORE;
        if (colorAttachments[index].loadOp == VK_ATTACHMENT_LOAD_OP_CLEAR)
            colorAttachments[index].clearValue.color = {{0.0f, 0.0f, 0.0f, 0.0f}};

        rtCount = index + 1;
    };

    setupColorAttachment(_1, 0);
    setupColorAttachment(_2, 1);
    setupColorAttachment(_3, 2);

    VkRenderingAttachmentInfo depthAttachment{};
    bool hasDepth   = (zb != nullptr);
    bool hasStencil = false;
    if (hasDepth)
    {
        // Determine stencil aspect only for formats that have a stencil plane.
        hasStencil = (HW.m_vkDepthFormat == VK_FORMAT_D24_UNORM_S8_UINT ||
                      HW.m_vkDepthFormat == VK_FORMAT_D32_SFLOAT_S8_UINT ||
                      HW.m_vkDepthFormat == VK_FORMAT_D16_UNORM_S8_UINT);
        VkImageAspectFlags depthAspect = VK_IMAGE_ASPECT_DEPTH_BIT |
                                         (hasStencil ? VK_IMAGE_ASPECT_STENCIL_BIT : 0u);

        VkImageLayout oldLayout = zb->currentLayout;

        if (zb->currentLayout != VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL) {
            buildBarrier(zb->image, depthAspect,
                zb->currentLayout, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
                VK_ACCESS_2_NONE, VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT);
            zb->currentLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        }

        depthAttachment.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
        depthAttachment.imageView = zb->view;
        depthAttachment.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        depthAttachment.loadOp = (oldLayout == VK_IMAGE_LAYOUT_UNDEFINED) ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;
        depthAttachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        if (depthAttachment.loadOp == VK_ATTACHMENT_LOAD_OP_CLEAR)
            depthAttachment.clearValue.depthStencil = {1.0f, 0};
    }

    // Flush all batched barriers (color + depth) in ONE call, after all buildBarrier calls
    if (barrierCount > 0)
    {
        vk_TransitionImages(cmd, barriers, barrierCount,
            VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
            VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT);
    }

    VkRenderingInfo renderInfo{};
    renderInfo.sType                    = VK_STRUCTURE_TYPE_RENDERING_INFO;
    renderInfo.renderArea.extent.width  = W;
    renderInfo.renderArea.extent.height = H;
    renderInfo.layerCount               = 1;
    renderInfo.flags                    = flags;
    renderInfo.colorAttachmentCount     = rtCount;
    renderInfo.pColorAttachments        = rtCount > 0 ? colorAttachments : nullptr;
    // Only set stencil attachment if the depth format actually has a stencil plane.
    // Passing a depth-only image view as pStencilAttachment is a spec violation.
    renderInfo.pDepthAttachment         = hasDepth ? &depthAttachment : nullptr;
    renderInfo.pStencilAttachment       = (hasDepth && hasStencil) ? &depthAttachment : nullptr;

    vkCmdBeginRendering(cmd, &renderInfo);
    RCache.m_ctx->m_pipelineDirty = true; // NEW: force full re-eval on the first draw of every new pass instance

    if (m_bViewportOverride)
    {
        vkCmdSetViewport(cmd, 0, 1, &m_overrideViewport);
        vkCmdSetScissor(cmd, 0, 1, &m_overrideScissor);
    }
    else
    {
        VkViewport viewport{};
        viewport.x        = 0.0f;
        viewport.y        = (float)H;
        viewport.width    = (float)W;
        viewport.height   = -(float)H;
        viewport.minDepth = 0.0f;
        viewport.maxDepth = 1.0f;
        vkCmdSetViewport(cmd, 0, 1, &viewport);

        VkRect2D scissor{};
        scissor.offset = {0, 0};
        scissor.extent = {W, H};
        vkCmdSetScissor(cmd, 0, 1, &scissor);
    }

    m_bRenderingPassActive     = true;
    m_activeRendertargetsCount = rtCount;

    // Clear the dirty flag so vk_EnsureRenderPassActive doesn't immediately 
    // kill this explicitly crafted pass on the next draw call.
    RCache.CheckAndResetRenderPassDirty();
}

// ─────────────────────────────────────────────────────────────────────────────
// phase_scene_prepare — clear G-Buffer and depth at the start of the frame
// ─────────────────────────────────────────────────────────────────────────────
void CRenderTarget::phase_scene_prepare()
{
    vk_ScopedPass passPrep(GetFrameCmd(), "Clear G-Buffer & Depth", vk_colors::GBuffer);

    // DX11's immediate context resets pipeline state per-draw, so its scene starts
    // clean even after the 3D-PDA path draws ~120 UI primitives first (see DX11
    // capture actions 2-122, then phase_scene_prepare at 124). VK CACHES state and
    // only rebinds on change, so those UI draws' blend/stencil/cull/vertex-layout
    // state leak into the scene's first G-buffer draws → glitched position/color and
    // the PDA losing the depth fight. Invalidate() (same call OnFrameBegin uses)
    // forces the scene to rebind every state fresh, matching DX11's clean start.
    RCache.InvalidateCtx();

    // Force RTs to UNDEFINED so u_setrt clears them properly ONCE per frame
    // r3 G-Buffer is 2-RT packed: slot0=rt_Position (packed normal+depth+hemi), slot1=rt_Color (albedo+gloss)
    // rt_Normal is NOT a separate MRT in r3 — normals are encoded into rt_Position.xy via gbuf_pack_normal()
    if (rt_Position && rt_Position->pRT) rt_Position->pRT->currentLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (rt_Color    && rt_Color->pRT)    rt_Color->pRT->currentLayout    = VK_IMAGE_LAYOUT_UNDEFINED;
    pZB.currentLayout = VK_IMAGE_LAYOUT_UNDEFINED;

    RCache.set_RT(rt_Position ? rt_Position->pRT : nullptr, 0);
    RCache.set_RT(rt_Color    ? rt_Color->pRT    : nullptr, 1);
    RCache.set_RT(nullptr, 2);
    RCache.set_ZB(&pZB);
    u_setrt(rt_Position, rt_Color, ref_rt(), &pZB);

    // We end the pass immediately because we just wanted to issue the LOAD_OP_CLEAR
    if (m_bRenderingPassActive)
    {
        vkCmdEndRendering(GetFrameCmd());
        m_bRenderingPassActive = false;
    }
}

// ─────────────────────────────────────────────────────────────────────────────
// phase_scene_begin — open G-Buffer pass (rt_Position + rt_Color + depth; r3 2-RT packed layout)
// ─────────────────────────────────────────────────────────────────────────────
void CRenderTarget::phase_scene_begin(VkRenderingFlags flags)
{

    // r3 G-Buffer: slot0=rt_Position (packed), slot1=rt_Color (albedo+gloss)
    RCache.set_RT(rt_Position ? rt_Position->pRT : nullptr, 0);
    RCache.set_RT(rt_Color    ? rt_Color->pRT    : nullptr, 1);
    RCache.set_RT(nullptr, 2);
    RCache.set_ZB(&pZB);
    u_setrt(rt_Position, rt_Color, ref_rt(), &pZB, flags);

    // Stencil - write 0x1 at pixel pos
    RCache.set_Stencil(TRUE, D3DCMP_ALWAYS, 0x01, 0xff, 0x7f, D3DSTENCILOP_KEEP, D3DSTENCILOP_REPLACE, D3DSTENCILOP_KEEP);

    // Misc - draw only front-faces
    RCache.set_CullMode(CULL_CCW);
    RCache.set_ColorWriteEnable();

    // Fix: Explicitly re-enable Depth Test/Write/Compare to recover from Invalidate()
    RCache.set_Z(TRUE);
    RCache.set_ZWrite(TRUE);
    RCache.set_ZFunc(D3DCMP_LESSEQUAL);
}

// ─────────────────────────────────────────────────────────────────────────────
// phase_occq — depth/stencil-only pass for light volume occlusion queries
// ─────────────────────────────────────────────────────────────────────────────
void CRenderTarget::phase_occq()
{
    VkCommandBuffer cmd = GetFrameCmd();

    if (m_bRenderingPassActive)
    {
        vkCmdEndRendering(cmd);
        m_bRenderingPassActive = false;
    }

    // Flush any pending uploads outside the render pass so vk_EnsureRenderPassActive
    // won't try to close the pass mid-query during light::vis_prepare().
    if (HW.HasPendingTransfers())
        HW.FlushDeferredTransfers();

    // Reset completed/abandoned occlusion queries OUTSIDE any render pass (Vulkan spec).
    HW.vk_ResetPendingOccqQueries(cmd);

    // Ensure G-Buffer depth/stencil writes are visible to occlusion depth/stencil tests.
    VkMemoryBarrier memBar{};
    memBar.sType         = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
    memBar.srcAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    memBar.dstAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT;
    vkCmdPipelineBarrier(
        cmd,
        VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
        VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
        0, 1, &memBar, 0, nullptr, 0, nullptr);

    m_bViewportOverride = false;
    u_setrt(dwWidth, dwHeight, nullptr, nullptr, nullptr, &pZB);

    RCache.set_Shader(s_occq);
    RCache.set_CullMode(CULL_CCW);
    RCache.set_Stencil(TRUE, D3DCMP_LESSEQUAL, 0x01, 0xff, 0x00);
    RCache.set_ColorWriteEnable(FALSE);
}

// ─────────────────────────────────────────────────────────────────────────────
// phase_scene_end — close G-Buffer pass; transition G-Buffer → SHADER_READ_ONLY
// ─────────────────────────────────────────────────────────────────────────────
void CRenderTarget::phase_scene_end()
{
    VkCommandBuffer cmd = GetFrameCmd();

    if (m_bRenderingPassActive)
    {
        vkCmdEndRendering(cmd);
        m_bRenderingPassActive = false;
    }

    // Transition G-Buffer images so the lighting/combine pass can sample them.
    // r3 G-Buffer is 2 RTs only: rt_Position (packed) and rt_Color (albedo).
    
    VkImageMemoryBarrier barriers[2];
    uint32_t barrierCount = 0;
    
    auto transitionToRead = [&](ref_rt& rt) {
        if (!rt || !rt->pRT) return;
        VkImageMemoryBarrier& b = barriers[barrierCount++];
        b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        b.pNext = nullptr;
        b.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        b.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        b.oldLayout = rt->pRT->currentLayout;
        b.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.image = rt->pRT->image;
        b.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        b.subresourceRange.baseMipLevel = 0;
        b.subresourceRange.levelCount = 1;
        b.subresourceRange.baseArrayLayer = 0;
        b.subresourceRange.layerCount = VK_REMAINING_ARRAY_LAYERS;
        
        rt->pRT->currentLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    };

    transitionToRead(rt_Position);
    transitionToRead(rt_Color);

    if (barrierCount > 0)
    {
        vk_TransitionImages(cmd, barriers, barrierCount,
            VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
            VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT);
    }

    // Clear RCache RT slots so no stale pointers remain.
    RCache.set_RT(nullptr, 0);
    RCache.set_RT(nullptr, 1);
    RCache.set_RT(nullptr, 2);
    RCache.set_ZB(nullptr);
}

// ─────────────────────────────────────────────────────────────────────────────
// Gaussian bloom filter weights (mirrors r4_rendertarget_phase_bloom.cpp)
// ─────────────────────────────────────────────────────────────────────────────
static void CalcGauss_k7(
    Fvector4& w0,
    Fvector4& w1,
    float r = 3.3f,
    float s_out = 1.f)
{
    float W[8];
    float mag = 0.f;
    for (int i = -7; i <= 0; i++) W[-i] = expf(-float(i * i) / (2.f * r * r));
    for (int i = 0; i < 8; i++) mag += i ? 2.f * W[i] : W[i];
    for (int i = 0; i < 8; i++) W[i] = s_out * W[i] / mag;

    w0.set(W[1], W[2], W[3], W[4]); // -1, -2, -3, -4
    w1.set(W[5], W[6], W[7], W[0]); // -5, -6, -7, 0
}

static void CalcGauss_wave(
    Fvector4& w0,
    Fvector4& w1,
    float r_base = 3.3f,
    float r_detail = 1.0f,
    float s_out = 1.f)
{
    Fvector4 t0, t1;
    CalcGauss_k7(w0, w1, r_base, s_out);
    CalcGauss_k7(t0, t1, r_detail, s_out);
    w0.add(t0);
    w1.add(t1);
}

// ─────────────────────────────────────────────────────────────────────────────
// phase_bloom_vk — mirrors DX11 phase_bloom() + phase_luminance():
//   Pass 0: bloom_build (rt_Generic_1 → rt_Bloom_1 256x256)
//   Passes 1-3: luminance downsample (rt_Bloom_1 → rt_LUM_64 → rt_LUM_8 → rt_LUM_pool[1] + swap)
//   Passes 4-5: bloom blur (slow separable 15-tap Gaussian or fast 4-tap filter,
//               rt_Bloom_1 → rt_Bloom_2 → rt_Bloom_1) for combine_2 sampling.
// ─────────────────────────────────────────────────────────────────────────────
void CRenderTarget::phase_bloom_vk(VkCommandBuffer cmd)
{
    if (!s_bloom || !s_luminance || !g_bloom_build || !g_bloom_filter ||
        !rt_Generic_1 || !rt_Generic_1->pRT ||
        !rt_Bloom_1   || !rt_Bloom_1->pRT   ||
        !rt_Bloom_2   || !rt_Bloom_2->pRT   ||
        !rt_LUM_64    || !rt_LUM_64->pRT    ||
        !rt_LUM_8     || !rt_LUM_8->pRT     ||
        !rt_LUM_pool[0] || !rt_LUM_pool[0]->pRT ||
        !rt_LUM_pool[1] || !rt_LUM_pool[1]->pRT)
    {
        return;
    }

#pragma pack(push, 4)
    struct v_build
    {
        Fvector4 p;
        Fvector2 uv0;
        Fvector2 uv1;
        Fvector2 uv2;
        Fvector2 uv3;
    };
    struct v_filter
    {
        Fvector4 p;
        Fvector4 uv[8];
    };
#pragma pack(pop)

    vk_ScopedPass passBloom(cmd, "Bloom & Luminance Adaptation", vk_colors::PostProcess);

    // stub_notransform_build.vs and stub_notransform_filter.vs transform P.xy by
    // (P.xy + 0.5) * screen_res.zw * 2 - 1 (flipped in Y). Because Vulkan sets
    // VkViewport to each RT's own dimensions (unlike DX11 which leaves screen size),
    // map quad corners using full screen coordinates so NDC spans [-1, +1] x [-1, +1].
    const float x0 = -0.5f;
    const float y0 = -0.5f;
    const float x1 = float(Device.dwWidth)  - 0.5f;
    const float y1 = float(Device.dwHeight) - 0.5f;

    auto prepareWriteRT = [&](ref_rt& rt, VkPipelineStageFlags2 srcStage) {
        if (rt->pRT->currentLayout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL)
        {
            vk_TransitionImageLayout(cmd, rt->pRT->image, VK_IMAGE_ASPECT_COLOR_BIT,
                VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                srcStage, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                VK_ACCESS_2_SHADER_READ_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
            rt->pRT->currentLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        }
    };

    auto finishReadRT = [&](ref_rt& rt, VkPipelineStageFlags2 dstStage) {
        vk_TransitionImageLayout(cmd, rt->pRT->image, VK_IMAGE_ASPECT_COLOR_BIT,
            rt->pRT->currentLayout, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, dstStage,
            VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_2_SHADER_READ_BIT);
        rt->pRT->currentLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    };

    // Because the quad maps [0, dstW] x [0, dstH] (instead of DX11's [0.5, dstW+0.5]
    // in a full-screen viewport), pixel center (i+0.5, j+0.5) interpolates at
    // (i+0.5)/dst rather than i/dst. Subtracting 0.5/dst from both a and b restores
    // exact DX11 sample centers (critical for the 8x8 -> 1x1 pass where 0.5/1 = 0.5).
    auto emitBuildQuad = [&](const Fvector2 aIn[4], const Fvector2 bIn[4], float dstW, float dstH) -> u32 {
        const float ox = 0.5f / dstW;
        const float oy = 0.5f / dstH;
        Fvector2 a[4], b[4];
        for (int k = 0; k < 4; ++k)
        {
            a[k].set(aIn[k].x - ox, aIn[k].y - oy);
            b[k].set(bIn[k].x - ox, bIn[k].y - oy);
        }
        u32 Offset = 0;
        v_build* pv = (v_build*)RCache.Vertex.Lock(4, g_bloom_build->vb_stride, Offset);
        pv->p.set(x0, y1, 0.f, 1.f);
        pv->uv0.set(a[0].x, b[0].y); pv->uv1.set(a[1].x, b[1].y); pv->uv2.set(a[2].x, b[2].y); pv->uv3.set(a[3].x, b[3].y); pv++;
        pv->p.set(x0, y0, 0.f, 1.f);
        pv->uv0.set(a[0].x, a[0].y); pv->uv1.set(a[1].x, a[1].y); pv->uv2.set(a[2].x, a[2].y); pv->uv3.set(a[3].x, a[3].y); pv++;
        pv->p.set(x1, y1, 0.f, 1.f);
        pv->uv0.set(b[0].x, b[0].y); pv->uv1.set(b[1].x, b[1].y); pv->uv2.set(b[2].x, b[2].y); pv->uv3.set(b[3].x, b[3].y); pv++;
        pv->p.set(x1, y0, 0.f, 1.f);
        pv->uv0.set(b[0].x, a[0].y); pv->uv1.set(b[1].x, a[1].y); pv->uv2.set(b[2].x, a[2].y); pv->uv3.set(b[3].x, a[3].y); pv++;
        RCache.Vertex.Unlock(4, g_bloom_build->vb_stride);
        return Offset;
    };

    auto emitFilterQuad = [&](float srcDim, float dstDim) -> u32 {
        const float o = 0.5f / dstDim;
        Fvector2 a[16], b[16];
        for (int k = 0; k < 16; ++k)
        {
            int _x = (k * 2 + 1) % 8;
            int _y = ((k / 4) * 2 + 1);
            a[k].set((float)_x, (float)_y).div(srcDim).sub(o);
            b[k].set(a[k]).add(1.f);
        }
        u32 Offset = 0;
        v_filter* pv = (v_filter*)RCache.Vertex.Lock(4, g_bloom_filter->vb_stride, Offset);
        pv->p.set(x0, y1, 0.f, 1.f);
        for (int t = 0; t < 8; ++t) pv->uv[t].set(a[t].x, b[t].y, b[t + 8].y, a[t + 8].x);
        pv++;
        pv->p.set(x0, y0, 0.f, 1.f);
        for (int t = 0; t < 8; ++t) pv->uv[t].set(a[t].x, a[t].y, a[t + 8].y, a[t + 8].x);
        pv++;
        pv->p.set(x1, y1, 0.f, 1.f);
        for (int t = 0; t < 8; ++t) pv->uv[t].set(b[t].x, b[t].y, b[t + 8].y, b[t + 8].x);
        pv++;
        pv->p.set(x1, y0, 0.f, 1.f);
        for (int t = 0; t < 8; ++t) pv->uv[t].set(b[t].x, a[t].y, a[t + 8].y, b[t + 8].x);
        pv++;
        RCache.Vertex.Unlock(4, g_bloom_filter->vb_stride);
        return Offset;
    };

    RCache.set_Stencil(FALSE);
    RCache.set_CullMode(CULL_NONE);
    RCache.set_ColorWriteEnable();
    RCache.set_Z(FALSE);

    // ── Pass 0: bloom_build (rt_Generic_1 → rt_Bloom_1 256x256) ──────────────
    finishReadRT(rt_Generic_1, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT);
    prepareWriteRT(rt_Bloom_1, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT);
    u_setrt(rt_Bloom_1, ref_rt(), ref_rt(), nullptr);
    {
        float _w = float(Device.dwWidth);
        float _h = float(Device.dwHeight);
        float _2w = _w / 2.f;
        float _2h = _h / 2.f;
        float _aspect_w = _2w / float(BLOOM_size_X);
        float _aspect_h = _2h / float(BLOOM_size_Y);
        Fvector2 one = { (1.f / _w) * _aspect_w, (1.f / _h) * _aspect_h };
        Fvector2 half = { .5f / _w, .5f / _h };
        Fvector2 a[4] = {
            { half.x,         half.y },
            { half.x + one.x, half.y },
            { half.x,         half.y + one.y },
            { half.x + one.x, half.y + one.y }
        };
        Fvector2 b[4] = {
            { 1.f + a[0].x, 1.f + a[0].y },
            { 1.f + a[1].x, 1.f + a[1].y },
            { 1.f + a[2].x, 1.f + a[2].y },
            { 1.f + a[3].x, 1.f + a[3].y }
        };
        u32 Offset = emitBuildQuad(a, b, float(BLOOM_size_X), float(BLOOM_size_Y));
        float s = ps_r2_ls_bloom_threshold;
        f_bloom_factor = .9f * f_bloom_factor + .1f * ps_r2_ls_bloom_speed * Device.fTimeDelta;
        RCache.set_Element(s_bloom->E[0]);
        RCache.set_c("b_params", s, s, s, f_bloom_factor);
        RCache.set_Geometry(g_bloom_build);
        RCache.Render(D3DPT_TRIANGLELIST, Offset, 0, 4, 0, 2);
    }
    if (m_bRenderingPassActive) { vkCmdEndRendering(cmd); m_bRenderingPassActive = false; }
    finishReadRT(rt_Bloom_1, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT);

    // Return rt_Generic_1 back to COLOR_ATTACHMENT_OPTIMAL so next frame's
    // vkRenderDeviceRender::OnFrameBegin barrier matches expected oldLayout.
    vk_TransitionImageLayout(cmd, rt_Generic_1->pRT->image, VK_IMAGE_ASPECT_COLOR_BIT,
        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
        VK_ACCESS_2_SHADER_READ_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
    rt_Generic_1->pRT->currentLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

    // ── Pass 1: bloom_luminance_1 (256x256 → rt_LUM_64 64x64) ────────────────
    prepareWriteRT(rt_LUM_64, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT);
    u_setrt(rt_LUM_64, ref_rt(), ref_rt(), nullptr);
    {
        float _w = float(BLOOM_size_X);
        float _h = float(BLOOM_size_Y);
        Fvector2 one = { 2.f / _w, 2.f / _h };
        Fvector2 half = { 1.f / _w, 1.f / _h };
        Fvector2 a[4] = {
            { half.x,         half.y },
            { half.x + one.x, half.y },
            { half.x,         half.y + one.y },
            { half.x + one.x, half.y + one.y }
        };
        Fvector2 b[4] = {
            { 1.f + a[0].x, 1.f + a[0].y },
            { 1.f + a[1].x, 1.f + a[1].y },
            { 1.f + a[2].x, 1.f + a[2].y },
            { 1.f + a[3].x, 1.f + a[3].y }
        };
        u32 Offset = emitBuildQuad(a, b, 64.f, 64.f);
        RCache.set_Element(s_luminance->E[0]);
        RCache.set_Geometry(g_bloom_build);
        RCache.Render(D3DPT_TRIANGLELIST, Offset, 0, 4, 0, 2);
    }
    if (m_bRenderingPassActive) { vkCmdEndRendering(cmd); m_bRenderingPassActive = false; }
    finishReadRT(rt_LUM_64, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT);

    // ── Pass 2: bloom_luminance_2 (64x64 → rt_LUM_8 8x8) ─────────────────────
    prepareWriteRT(rt_LUM_8, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT);
    u_setrt(rt_LUM_8, ref_rt(), ref_rt(), nullptr);
    {
        u32 Offset = emitFilterQuad(64.f, 8.f);
        RCache.set_Element(s_luminance->E[1]);
        RCache.set_Geometry(g_bloom_filter);
        RCache.Render(D3DPT_TRIANGLELIST, Offset, 0, 4, 0, 2);
    }
    if (m_bRenderingPassActive) { vkCmdEndRendering(cmd); m_bRenderingPassActive = false; }
    finishReadRT(rt_LUM_8, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT);

    // ── Pass 3: bloom_luminance_3 (8x8 + t_LUM_src → rt_LUM_pool[1] 1x1) ─────
    prepareWriteRT(rt_LUM_pool[1],
        VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT);
    u_setrt(rt_LUM_pool[1], ref_rt(), ref_rt(), nullptr);
    {
        u32 Offset = emitFilterQuad(8.f, 1.f);

        f_luminance_adapt = .9f * f_luminance_adapt + .1f * Device.fTimeDelta * ps_r2_tonemap_adaptation;
        float amount = ps_r2_ls_flags.test(R2FLAG_TONEMAP) ? ps_r2_tonemap_amount : 0.f;
        Fvector3 _none, _full, _result;
        _none.set(1.f, 0.f, 1.f);
        _full.set(ps_r2_tonemap_middlegray, 1.f, ps_r2_tonemap_low_lum);
        _result.lerp(_none, _full, amount);

        RCache.set_Element(s_luminance->E[2]);
        RCache.set_Geometry(g_bloom_filter);
        RCache.set_c("MiddleGray", _result.x, _result.y, _result.z, f_luminance_adapt);
        RCache.Render(D3DPT_TRIANGLELIST, Offset, 0, 4, 0, 2);
    }
    if (m_bRenderingPassActive) { vkCmdEndRendering(cmd); m_bRenderingPassActive = false; }
    finishReadRT(rt_LUM_pool[1],
        VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT);

    std::swap(rt_LUM_pool[0], rt_LUM_pool[1]);
    t_LUM_src->surface_set(nullptr);
    t_LUM_dest->surface_set(nullptr);

    // ── Passes 4-5: Bloom blur (rt_Bloom_1 → rt_Bloom_2 → rt_Bloom_1) ────────
    // rt_Bloom_1 is currently in SHADER_READ_ONLY_OPTIMAL from Pass 0.
    if (ps_r2_ls_flags.test(R2FLAG_FASTBLOOM))
    {
        const float _w = float(BLOOM_size_X);
        const float _h = float(BLOOM_size_Y);
        const float ddw = (1.f / _w) * ps_r2_ls_bloom_kernel_b;
        const float ddh = (1.f / _h) * ps_r2_ls_bloom_kernel_b;
        const Fvector2 p0 = { .5f / _w, .5f / _h };
        Fvector2 a[4] = {
            { p0.x - ddw, p0.y - ddh },
            { p0.x + ddw, p0.y + ddh },
            { p0.x + ddw, p0.y - ddh },
            { p0.x - ddw, p0.y + ddh }
        };
        Fvector2 b[4] = {
            { 1.f + a[0].x, 1.f + a[0].y },
            { 1.f + a[1].x, 1.f + a[1].y },
            { 1.f + a[2].x, 1.f + a[2].y },
            { 1.f + a[3].x, 1.f + a[3].y }
        };
        u32 Offset = emitBuildQuad(a, b, _w, _h);

        // Pass 4 (P0): rt_Bloom_1 → rt_Bloom_2
        prepareWriteRT(rt_Bloom_2, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT);
        u_setrt(rt_Bloom_2, ref_rt(), ref_rt(), nullptr);
        RCache.set_Element(s_bloom->E[3]);
        RCache.set_Geometry(g_bloom_build);
        RCache.Render(D3DPT_TRIANGLELIST, Offset, 0, 4, 0, 2);
        if (m_bRenderingPassActive) { vkCmdEndRendering(cmd); m_bRenderingPassActive = false; }
        finishReadRT(rt_Bloom_2, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT);

        // Pass 5 (P1): rt_Bloom_2 → rt_Bloom_1
        prepareWriteRT(rt_Bloom_1, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT);
        u_setrt(rt_Bloom_1, ref_rt(), ref_rt(), nullptr);
        RCache.set_Element(s_bloom->E[4]);
        RCache.set_Geometry(g_bloom_build);
        RCache.Render(D3DPT_TRIANGLELIST, Offset, 0, 4, 0, 2);
        if (m_bRenderingPassActive) { vkCmdEndRendering(cmd); m_bRenderingPassActive = false; }
        finishReadRT(rt_Bloom_1, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT);
    }
    else
    {
        // Slow separable Gaussian filter (mirrors r4_rendertarget_phase_bloom.cpp).
        // Subtract half-texel (0.5/BLOOM_size_X, 0.5/BLOOM_size_Y) from DX11's a_k
        // so pixel center (i+0.5, j+0.5) under Vulkan's RT-sized viewport matches DX11.
        auto emitBloomGaussQuad = [&](const Fvector4 a[8]) -> u32 {
            u32 Offset = 0;
            v_filter* pv = (v_filter*)RCache.Vertex.Lock(4, g_bloom_filter->vb_stride, Offset);
            // 0 - LB
            pv->p.set(x0, y1, 0.f, 1.f);
            pv->uv[0].set(a[0].x, 1.f + a[0].y, 0.f, 0.f);
            for (int k = 1; k < 8; ++k) pv->uv[k].set(a[k].x, 1.f + a[k].y, 1.f + a[k].z, a[k].w);
            pv++;
            // 1 - LT
            pv->p.set(x0, y0, 0.f, 1.f);
            pv->uv[0].set(a[0].x, a[0].y, 0.f, 0.f);
            for (int k = 1; k < 8; ++k) pv->uv[k].set(a[k].x, a[k].y, a[k].z, a[k].w);
            pv++;
            // 2 - RB
            pv->p.set(x1, y1, 0.f, 1.f);
            pv->uv[0].set(1.f + a[0].x, 1.f + a[0].y, 0.f, 0.f);
            for (int k = 1; k < 8; ++k) pv->uv[k].set(1.f + a[k].x, 1.f + a[k].y, 1.f + a[k].z, 1.f + a[k].w);
            pv++;
            // 3 - RT
            pv->p.set(x1, y0, 0.f, 1.f);
            pv->uv[0].set(1.f + a[0].x, a[0].y, 0.f, 0.f);
            for (int k = 1; k < 8; ++k) pv->uv[k].set(1.f + a[k].x, a[k].y, a[k].z, 1.f + a[k].w);
            pv++;
            RCache.Vertex.Unlock(4, g_bloom_filter->vb_stride);
            return Offset;
        };

        const float _w = float(BLOOM_size_X);
        const float _h = float(BLOOM_size_Y);
        const Fvector2 two  = { 2.f / _w, 2.f / _h };
        const Fvector2 one  = { 1.f / _w, 1.f / _h };
        const Fvector2 half = { .5f / _w, .5f / _h };

        // Pass 4: Horizontal filter (rt_Bloom_1 → rt_Bloom_2)
        {
            Fvector4 a[8];
            a[0].set(0.f, 0.f, 0.f, 0.f);
            a[1].set(-one.x - half.x, 0.f, 0.f, one.x + half.x);
            for (int k = 2; k < 8; ++k)
                a[k].set(a[k - 1].x - two.x, 0.f, 0.f, a[k - 1].w + two.x);

            u32 Offset = emitBloomGaussQuad(a);
            Fvector4 w0, w1;
            const float kernel = ps_r2_ls_bloom_kernel_g;
            CalcGauss_wave(w0, w1, kernel, kernel / 3.f, ps_r2_ls_bloom_kernel_scale);

            prepareWriteRT(rt_Bloom_2, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT);
            u_setrt(rt_Bloom_2, ref_rt(), ref_rt(), nullptr);
            RCache.set_Element(s_bloom->E[1]);
            RCache.set_ca("weight", 0, w0);
            RCache.set_ca("weight", 1, w1);
            RCache.set_Geometry(g_bloom_filter);
            RCache.Render(D3DPT_TRIANGLELIST, Offset, 0, 4, 0, 2);
            if (m_bRenderingPassActive) { vkCmdEndRendering(cmd); m_bRenderingPassActive = false; }
            finishReadRT(rt_Bloom_2, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT);
        }

        // Pass 5: Vertical filter (rt_Bloom_2 → rt_Bloom_1)
        {
            Fvector4 a[8];
            a[0].set(0.f, 0.f, 0.f, 0.f);
            a[1].set(0.f, -one.y - half.y, one.y + half.y, 0.f);
            for (int k = 2; k < 8; ++k)
                a[k].set(0.f, a[k - 1].y - two.y, a[k - 1].z + two.y, 0.f);

            u32 Offset = emitBloomGaussQuad(a);
            Fvector4 w0, w1;
            const float kernel = ps_r2_ls_bloom_kernel_g * float(Device.dwHeight) / float(Device.dwWidth);
            CalcGauss_wave(w0, w1, kernel, kernel / 3.f, ps_r2_ls_bloom_kernel_scale);

            prepareWriteRT(rt_Bloom_1, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT);
            u_setrt(rt_Bloom_1, ref_rt(), ref_rt(), nullptr);
            RCache.set_Element(s_bloom->E[2]);
            RCache.set_ca("weight", 0, w0);
            RCache.set_ca("weight", 1, w1);
            RCache.set_Geometry(g_bloom_filter);
            RCache.Render(D3DPT_TRIANGLELIST, Offset, 0, 4, 0, 2);
            if (m_bRenderingPassActive) { vkCmdEndRendering(cmd); m_bRenderingPassActive = false; }
            finishReadRT(rt_Bloom_1, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT);
        }
    }

    // Clear bloom target when a menu post-process UI is active (matches DX11).
    const bool _menu_pp = g_pGamePersistent ? g_pGamePersistent->OnRenderPPUI_query() : false;
    if (_menu_pp)
    {
        VkImage bloomImg = rt_Bloom_1->pRT->image;
        vk_TransitionImageLayout(cmd, bloomImg, VK_IMAGE_ASPECT_COLOR_BIT,
            rt_Bloom_1->pRT->currentLayout, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_PIPELINE_STAGE_2_TRANSFER_BIT,
            VK_ACCESS_2_SHADER_READ_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
        VkClearColorValue zeroClear{};
        VkImageSubresourceRange range{};
        range.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        range.levelCount = 1;
        range.layerCount = 1;
        vkCmdClearColorImage(cmd, bloomImg, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &zeroClear, 1, &range);
        vk_TransitionImageLayout(cmd, bloomImg, VK_IMAGE_ASPECT_COLOR_BIT,
            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
            VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_ACCESS_2_SHADER_READ_BIT);
        rt_Bloom_1->pRT->currentLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    }

    RCache.set_Z(TRUE);
    RCache.set_RT(nullptr, 0);
}

// ─────────────────────────────────────────────────────────────────────────────
// phase_combine — deferred combine quad → rt_Generic_0, then blit to swapchain
// ─────────────────────────────────────────────────────────────────────────────
void CRenderTarget::phase_combine(VkCommandBuffer cmd, VkImage swapchainImage, VkImageView /*swapchainView*/)
{
    if (!s_combine || !g_combine) return;

    // ── 0. Initialize luminance pool to ~0.5f on first use + bind ping-pong ───
    if (!m_bLumPoolInitialized && rt_LUM_pool[0] && rt_LUM_pool[1] &&
        rt_LUM_pool[0]->pRT && rt_LUM_pool[1]->pRT)
    {
        for (int it = 0; it < 2; ++it)
        {
            if (rt_LUM_pool[it]->pRT->currentLayout == VK_IMAGE_LAYOUT_UNDEFINED)
            {
                VkImage img = rt_LUM_pool[it]->pRT->image;
                vk_TransitionImageLayout(cmd, img, VK_IMAGE_ASPECT_COLOR_BIT,
                    VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                    VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_2_TRANSFER_BIT,
                    0, VK_ACCESS_2_TRANSFER_WRITE_BIT);

                VkClearColorValue clearVal{};
                clearVal.float32[0] = 127.f / 255.f;
                clearVal.float32[1] = 127.f / 255.f;
                clearVal.float32[2] = 127.f / 255.f;
                clearVal.float32[3] = 127.f / 255.f;
                VkImageSubresourceRange range{};
                range.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
                range.levelCount = 1;
                range.layerCount = 1;
                vkCmdClearColorImage(cmd, img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &clearVal, 1, &range);

                vk_TransitionImageLayout(cmd, img, VK_IMAGE_ASPECT_COLOR_BIT,
                    VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                    VK_PIPELINE_STAGE_2_TRANSFER_BIT,
                    VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                    VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_ACCESS_2_SHADER_READ_BIT);

                rt_LUM_pool[it]->pRT->currentLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            }
        }
        m_bLumPoolInitialized = true;
    }

    if (t_LUM_src && rt_LUM_pool[0])
        t_LUM_src->surface_set(rt_LUM_pool[0]->pSurface);
    if (t_LUM_dest && rt_LUM_pool[1])
        t_LUM_dest->surface_set(rt_LUM_pool[1]->pSurface);

    // ── 1. Force-clear rt_Generic_0/1 on first use this frame ────────────────
    if (rt_Generic_0 && rt_Generic_0->pRT) rt_Generic_0->pRT->currentLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (rt_Generic_1 && rt_Generic_1->pRT) rt_Generic_1->pRT->currentLayout = VK_IMAGE_LAYOUT_UNDEFINED;

    // ── 2. Open rendering pass targeting rt_Generic_0 (low) + rt_Generic_1 (high) ──
    u_setrt(rt_Generic_0, rt_Generic_1, ref_rt(), &pZB);
    RCache.set_RT(rt_Generic_0 ? rt_Generic_0->pRT : nullptr, 0);
    RCache.set_RT(rt_Generic_1 ? rt_Generic_1->pRT : nullptr, 1);
    RCache.set_ZB(&pZB);
    RCache.set_CullMode(CULL_NONE);
    RCache.set_ColorWriteEnable();

    // Sky must NOT touch stencil. It is drawn before the stencil-masked combine
    // quad; if it inherits the scene pass's REPLACE/ref=1 stencil state it will
    // write stencil=1 into sky pixels, causing the combine quad (test 1<=stencil)
    // to pass on the sky and overwrite it. Force stencil off for the sky draws.
    RCache.set_Stencil(FALSE);

    {
        vk_ScopedPass passSky(cmd, "Environment Sky & Clouds", vk_colors::PostProcess);
        if (g_pGamePersistent)
        {
            g_pGamePersistent->Environment().RenderSky();
            g_pGamePersistent->Environment().RenderClouds();
        }
    }

    // ── 3. Gather environment & sun constants (mirrors R4 phase_combine) ──────
    Fvector4 ambclr = { 0.2f, 0.2f, 0.2f, 0.f };
    Fvector4 envclr = { 0.5f, 0.5f, 0.5f, 1.f };
    Fvector4 fogclr = { 0.f,  0.f,  0.f,  0.f };
    Fvector4 sunclr = { 1.f, 0.95f, 0.8f, 0.5f };
    Fvector4 sundir = { 0.f, -1.f, 0.f, 0.f };

    if (g_pGamePersistent && g_pGamePersistent->Environment().CurrentEnv)
    {
        CEnvDescriptorMixer& envdesc = *g_pGamePersistent->Environment().CurrentEnv;
        const float minamb = 0.001f;
        ambclr.set(
            _max(envdesc.ambient.x * 2.f, minamb),
            _max(envdesc.ambient.y * 2.f, minamb),
            _max(envdesc.ambient.z * 2.f, minamb), 0.f);
        // Matches DX11's r3_rendertarget_phase_combine.cpp — was missing entirely in
        // the VK port, causing ambient/fill lighting to be under-scaled vs DX11.
        const float ambScale = ps_r2_sun_lumscale_amb + g_pGamePersistent->nv_shader_data.lum_factor;
        ambclr.mul(ambScale);

        envclr.set(
            envdesc.hemi_color.x * 2.f + EPS,
            envdesc.hemi_color.y * 2.f + EPS,
            envdesc.hemi_color.z * 2.f + EPS,
            envdesc.weight);
        // Matches DX11's r3_rendertarget_phase_combine.cpp — was missing entirely in
        // the VK port. Even at the default ps_r2_sun_lumscale_hemi=1.0, this is an
        // unconditional extra 2x on hemisphere/ambient environment lighting.
        envclr.x *= 2.f * ps_r2_sun_lumscale_hemi;
        envclr.y *= 2.f * ps_r2_sun_lumscale_hemi;
        envclr.z *= 2.f * ps_r2_sun_lumscale_hemi;

        fogclr.set(envdesc.fog_color.x, envdesc.fog_color.y, envdesc.fog_color.z, 0.f);

        light* fuckingsun = (light*)RImplementation.Lights.sun_adapted._get();
        if (fuckingsun)
        {
            Fvector L_dir, L_clr;
            L_clr.set(fuckingsun->color.r, fuckingsun->color.g, fuckingsun->color.b);
            // u_diffuse2s: approximate specular intensity from diffuse
            float L_spec = L_clr.x * 0.3f + L_clr.y * 0.48f + L_clr.z * 0.22f;
            Device.mView.transform_dir(L_dir, fuckingsun->direction);
            L_dir.normalize();
            sunclr.set(L_clr.x, L_clr.y, L_clr.z, L_spec);
            sundir.set(L_dir.x, L_dir.y, L_dir.z, 0.f);
        }
    }

    if (strstr(Core.Params, "-no_env"))
    {
        ambclr.set(0.f, 0.f, 0.f, 0.f);
        envclr.set(0.f, 0.f, 0.f, 0.f);
    }

    // ── 4. Fill FVF::TL fullscreen NDC quad ──────────────────────────────────
    u32 Offset;
    const float scale_X = float(Device.dwWidth)  / float(TEX_jitter);
    const float scale_Y = float(Device.dwHeight) / float(TEX_jitter);

    FVF::TL* pv = (FVF::TL*)RCache.Vertex.Lock(4, g_combine->vb_stride, Offset);
    pv->set(-1.f,  1.f, 0.f, 1.f, 0, 0.f,     scale_Y); pv++;
    pv->set(-1.f, -1.f, 0.f, 0.f, 0, 0.f,     0.f);     pv++;
    pv->set( 1.f,  1.f, 1.f, 1.f, 0, scale_X, scale_Y); pv++;
    pv->set( 1.f, -1.f, 1.f, 0.f, 0, scale_X, 0.f);     pv++;
    RCache.Vertex.Unlock(4, g_combine->vb_stride);

    // ── 5. Draw — combine_1.vs + combine_1_nomsaa.ps ─────────────────────────
    RCache.set_Stencil(TRUE, D3DCMP_LESSEQUAL, 0x01, 0xff, 0x00);

    RCache.set_Element(s_combine->E[0]);
    RCache.set_Geometry(g_combine);

    RCache.set_c("m_v2w",          Device.mInvView);

    RCache.set_c("L_ambient",      ambclr);
    RCache.set_c("Ldynamic_color", sunclr);
    RCache.set_c("Ldynamic_dir",   sundir);
    // Send env_color directly (matches DX11's r3_rendertarget_phase_combine.cpp).
    // The shared binder_env_color (Blender_Recorder_StandartBinding.cpp) independently
    // reimplements this formula but is missing the *2*ps_r2_sun_lumscale_hemi factor —
    // do not rely on it here; this explicit set_c must be the authoritative source.
    RCache.set_c("env_color",      envclr);
    RCache.set_c("fog_color",      fogclr);

    /* Now handled by binder_pos_decompression_params
    float VertTan = -1.0f * tanf(deg2rad(Device.fFOV / 2.0f));
    float HorzTan = -VertTan / Device.fASPECT;
    RCache.set_c("pos_decompression_params",
                 HorzTan, VertTan,
                 (2.0f * HorzTan) / (float)Device.dwWidth,
                 (2.0f * VertTan) / (float)Device.dwHeight);
    RCache.set_c("pos_decompression_params2",
                 (float)Device.dwWidth, (float)Device.dwHeight,
                 1.0f / (float)Device.dwWidth, 1.0f / (float)Device.dwHeight);
    */

    {
        vk_ScopedPass passCombine1(cmd, "Deferred Combine Shading (combine_1)", vk_colors::PostProcess);
        RCache.Render(D3DPT_TRIANGLELIST, Offset, 0, 4, 0, 2);
    }

    // End the combine_1 render pass since render_forward binds only rt_Generic_0 + pZB
    if (m_bRenderingPassActive)
    {
        vkCmdEndRendering(cmd);
        m_bRenderingPassActive = false;
    }

    // ── 6. Forward rendering (transparents, particles, HUD) → rt_Generic_0 ──
    // Runs before phase_bloom_vk() + combine_2, matching DX11 phase_combine order.
    u_setrt(rt_Generic_0, nullptr, nullptr, &pZB);
    RCache.set_RT(rt_Generic_0 ? rt_Generic_0->pRT : nullptr, 0);
    RCache.set_RT(nullptr, 1);
    RCache.set_ZB(&pZB);
    RCache.set_CullMode(CULL_CCW);
    RCache.set_Stencil(FALSE);
    RCache.set_ColorWriteEnable();
    RCache.set_Z(TRUE);
    RCache.set_ZWrite(TRUE);
    RCache.set_ZFunc(D3DCMP_LESSEQUAL);
    RCache.set_Blend(FALSE);

    RImplementation.render_forward();

    if (m_bRenderingPassActive)
    {
        vkCmdEndRendering(cmd);
        m_bRenderingPassActive = false;
    }

    // ── 7. Bloom & luminance adaptation (rt_Generic_1 → rt_LUM_pool & rt_Bloom_1) ──
    phase_bloom_vk(cmd);

    // ── 8. Combine-2 (rt_Generic_0 + rt_Bloom_1 → rt_Color) ──────────────────
    // Composites blurred bloom, Uncharted2 tonemap (if enabled), img_corrections
    // (r__exposure/r__gamma/r__saturation), mblur, and vignette into rt_Color.
    if (!rt_Generic_0 || !rt_Generic_0->pRT || !rt_Color || !rt_Color->pRT) return;

    // ── 7b. Distortion mask → rt_Generic_1 (mirrors r4_rendertarget_phase_combine.cpp) ──
    // phase_bloom_vk() is done reading rt_Generic_1 and left it COLOR_ATTACHMENT_OPTIMAL.
    BOOL bDistort = RImplementation.o.distortion_enabled && rt_Generic_1 && rt_Generic_1->pRT;
    if (bDistort &&
        RImplementation.GMBase.RGraph.mapStaticSorted.Distort.empty() &&
        RImplementation.GMBase.RGraph.mapDynamicSorted.Distort.empty() &&
        RImplementation.GMBase.RGraph.mapHUDSorted.Distort.empty())
        bDistort = FALSE;

    if (bDistort)
    {
        vk_ScopedPass passDistort(cmd, "Distortion Mask", vk_colors::PostProcess);

        u_setrt(rt_Generic_1, nullptr, nullptr, &pZB);
        RCache.set_RT(rt_Generic_1->pRT, 0);
        RCache.set_RT(nullptr, 1);
        RCache.set_ZB(&pZB);

        VkClearAttachment clr{};
        clr.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        clr.colorAttachment = 0;
        clr.clearValue.color = {{ 127.f / 255.f, 127.f / 255.f, 0.f, 127.f / 255.f }};
        VkClearRect rect{};
        rect.rect.extent = { rt_Generic_1->dwWidth, rt_Generic_1->dwHeight };
        rect.layerCount = 1;
        vkCmdClearAttachments(cmd, 1, &clr, 1, &rect);

        RCache.set_CullMode(CULL_CCW);
        RCache.set_Stencil(FALSE);
        RCache.set_ColorWriteEnable();
        RImplementation.GMBase.r_dsgraph_render_distort();

        if (m_bRenderingPassActive)
        {
            vkCmdEndRendering(cmd);
            m_bRenderingPassActive = false;
        }

        vk_TransitionImageLayout(cmd, rt_Generic_1->pRT->image, VK_IMAGE_ASPECT_COLOR_BIT,
            rt_Generic_1->pRT->currentLayout, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
            VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_2_SHADER_READ_BIT);
        rt_Generic_1->pRT->currentLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    }

    vk_TransitionImageLayout(cmd, rt_Generic_0->pRT->image, VK_IMAGE_ASPECT_COLOR_BIT,
        rt_Generic_0->pRT->currentLayout, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
        VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_2_SHADER_READ_BIT);
    rt_Generic_0->pRT->currentLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

    // Drain combine_1 fragment reads of rt_Color before reusing rt_Color as LDR output.
    vk_TransitionImageLayout(cmd, rt_Color->pRT->image, VK_IMAGE_ASPECT_COLOR_BIT,
        rt_Color->pRT->currentLayout, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
        VK_ACCESS_2_SHADER_READ_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
    rt_Color->pRT->currentLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

    if (g_aa_AA)
    {
#pragma pack(push, 4)
        struct v_aa
        {
            Fvector4 p;
            Fvector2 uv0;
            Fvector2 uv1;
            Fvector2 uv2;
            Fvector2 uv3;
            Fvector2 uv4;
            Fvector4 uv5;
            Fvector4 uv6;
        };
#pragma pack(pop)

        u_setrt(rt_Color, ref_rt(), ref_rt(), &pZB);
        RCache.set_RT(rt_Color->pRT, 0);
        RCache.set_RT(nullptr, 1);
        RCache.set_ZB(&pZB);
        RCache.set_CullMode(CULL_NONE);
        RCache.set_Stencil(FALSE);
        RCache.set_ColorWriteEnable();
        RCache.set_Z(FALSE);
        RCache.set_ZWrite(FALSE);
        RCache.set_Blend(FALSE);

        const float _w = float(Device.dwWidth);
        const float _h = float(Device.dwHeight);
        const float ddw = 1.f / _w;
        const float ddh = 1.f / _h;
        // stub_notransform_aa_aa.vs adds +0.5 to P.xy before normalizing by screen_res;
        // using [-0.5, W-0.5] x [-0.5, H-0.5] with p0=(0,0), p1=(1,1) yields exact
        // DX11 pixel-center UVs ((i+0.5)/W, (j+0.5)/H).
        const float x0 = -0.5f;
        const float y0 = -0.5f;
        const float x1 = _w - 0.5f;
        const float y1 = _h - 0.5f;
        const Fvector2 p0 = { 0.f, 0.f };
        const Fvector2 p1 = { 1.f, 1.f };

        u32 aaOffset = 0;
        v_aa* pva = (v_aa*)RCache.Vertex.Lock(4, g_aa_AA->vb_stride, aaOffset);
        // 0 - LB
        pva->p.set(x0, y1, 0.f, 1.f);
        pva->uv0.set(p0.x, p1.y);
        pva->uv1.set(p0.x - ddw, p1.y - ddh);
        pva->uv2.set(p0.x + ddw, p1.y + ddh);
        pva->uv3.set(p0.x + ddw, p1.y - ddh);
        pva->uv4.set(p0.x - ddw, p1.y + ddh);
        pva->uv5.set(p0.x - ddw, p1.y, p1.y, p0.x + ddw);
        pva->uv6.set(p0.x, p1.y - ddh, p1.y + ddh, p0.x);
        pva++;
        // 1 - LT
        pva->p.set(x0, y0, 0.f, 1.f);
        pva->uv0.set(p0.x, p0.y);
        pva->uv1.set(p0.x - ddw, p0.y - ddh);
        pva->uv2.set(p0.x + ddw, p0.y + ddh);
        pva->uv3.set(p0.x + ddw, p0.y - ddh);
        pva->uv4.set(p0.x - ddw, p0.y + ddh);
        pva->uv5.set(p0.x - ddw, p0.y, p0.y, p0.x + ddw);
        pva->uv6.set(p0.x, p0.y - ddh, p0.y + ddh, p0.x);
        pva++;
        // 2 - RB
        pva->p.set(x1, y1, 0.f, 1.f);
        pva->uv0.set(p1.x, p1.y);
        pva->uv1.set(p1.x - ddw, p1.y - ddh);
        pva->uv2.set(p1.x + ddw, p1.y + ddh);
        pva->uv3.set(p1.x + ddw, p1.y - ddh);
        pva->uv4.set(p1.x - ddw, p1.y + ddh);
        pva->uv5.set(p1.x - ddw, p1.y, p1.y, p1.x + ddw);
        pva->uv6.set(p1.x, p1.y - ddh, p1.y + ddh, p1.x);
        pva++;
        // 3 - RT
        pva->p.set(x1, y0, 0.f, 1.f);
        pva->uv0.set(p1.x, p0.y);
        pva->uv1.set(p1.x - ddw, p0.y - ddh);
        pva->uv2.set(p1.x + ddw, p0.y + ddh);
        pva->uv3.set(p1.x + ddw, p0.y - ddh);
        pva->uv4.set(p1.x - ddw, p0.y + ddh);
        pva->uv5.set(p1.x - ddw, p0.y, p0.y, p1.x + ddw);
        pva->uv6.set(p1.x, p0.y - ddh, p0.y + ddh, p1.x);
        pva++;
        RCache.Vertex.Unlock(4, g_aa_AA->vb_stride);

        static Fmatrix m_saved_viewproj = Fidentity;
        Fmatrix m_current;
        if (!Device.m_SecondViewport.IsSVPFrame())
        {
            Matrix_previous.mul(m_saved_viewproj, Device.mInvView);
            m_current.set(Device.mProject);
            m_saved_viewproj.set(Device.mFullTransform);
        }
        else
        {
            m_current.set(Device.mProject);
        }
        Fvector2 m_blur_scale;
        const float mb = ps_r2_mblur / 2.f;
        m_blur_scale.set(mb, -mb).div(12.f);

        if (ps_r2_ls_flags.test(R2FLAG_AA))
            RCache.set_Element(s_combine->E[bDistort ? 3 : 1]);
        else
            RCache.set_Element(s_combine->E[bDistort ? 4 : 2]);

        RCache.set_c("e_barrier", ps_r2_aa_barier.x, ps_r2_aa_barier.y, ps_r2_aa_barier.z, 0.f);
        RCache.set_c("e_weights", ps_r2_aa_weight.x, ps_r2_aa_weight.y, ps_r2_aa_weight.z, 0.f);
        RCache.set_c("e_kernel",  ps_r2_aa_kernel, ps_r2_aa_kernel, ps_r2_aa_kernel, 0.f);
        RCache.set_c("m_current",  m_current);
        RCache.set_c("m_previous", Matrix_previous);
        RCache.set_c("m_blur",     m_blur_scale.x, m_blur_scale.y, 0.f, 0.f);
        RCache.set_c("mask_control", ps_r2_mask_control.x, ps_r2_mask_control.y, ps_r2_mask_control.z, ps_r2_mask_control.w);

        RCache.set_c("tnmp_a", ps_r2_tnmp_a);
        RCache.set_c("tnmp_b", ps_r2_tnmp_b);
        RCache.set_c("tnmp_c", ps_r2_tnmp_c);
        RCache.set_c("tnmp_d", ps_r2_tnmp_d);
        RCache.set_c("tnmp_e", ps_r2_tnmp_e);
        RCache.set_c("tnmp_f", ps_r2_tnmp_f);
        RCache.set_c("tnmp_w", ps_r2_tnmp_w);
        RCache.set_c("tnmp_exposure", ps_r2_tnmp_exposure);
        RCache.set_c("tnmp_gamma",    ps_r2_tnmp_gamma);
        RCache.set_c("tnmp_onoff",    ps_r2_tnmp_onoff);

        RCache.set_Geometry(g_aa_AA);
        {
            vk_ScopedPass passCombine2(cmd, "Post-Process Combine (combine_2 + Bloom)", vk_colors::PostProcess);
            RCache.Render(D3DPT_TRIANGLELIST, aaOffset, 0, 4, 0, 2);
        }
    }

    if (m_bRenderingPassActive)
    {
        vkCmdEndRendering(cmd);
        m_bRenderingPassActive = false;
    }
    if (bDistort)
    {
        vk_TransitionImageLayout(cmd, rt_Generic_1->pRT->image, VK_IMAGE_ASPECT_COLOR_BIT,
            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
            VK_ACCESS_2_SHADER_READ_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
        rt_Generic_1->pRT->currentLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    }
    RCache.set_RT(nullptr, 0);
    RCache.set_RT(nullptr, 1);
    RCache.set_Stencil(FALSE);

    // ── 9. Blit rt_Color → swapchain ─────────────────────────────────────────
    VkImage srcImage = rt_Color->pRT->image;

    vk_ScopedPass passBlit(cmd, "Blit rt_Color -> Swapchain Backbuffer", vk_colors::PostProcess);

    vk_TransitionImageLayout(cmd, srcImage, VK_IMAGE_ASPECT_COLOR_BIT,
        rt_Color->pRT->currentLayout, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
        VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_2_TRANSFER_BIT,
        VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
    rt_Color->pRT->currentLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;

    vk_TransitionImageLayout(cmd, swapchainImage, VK_IMAGE_ASPECT_COLOR_BIT,
        VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_2_TRANSFER_BIT,
        VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);

    VkImageBlit region{};
    region.srcSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    region.srcSubresource.layerCount = 1;
    region.srcOffsets[0] = {0, 0, 0};
    region.srcOffsets[1] = {(int32_t)dwWidth, (int32_t)dwHeight, 1};
    region.dstSubresource = region.srcSubresource;
    region.dstOffsets[0] = {0, 0, 0};
    region.dstOffsets[1] = {(int32_t)HW.m_vkSCExtent.width, (int32_t)HW.m_vkSCExtent.height, 1};
    vkCmdBlitImage(cmd,
        srcImage,       VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
        swapchainImage, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        1, &region, VK_FILTER_LINEAR);

    // Transition swapchain → COLOR_ATTACHMENT_OPTIMAL so UI can draw over it
    vk_TransitionImageLayout(cmd, swapchainImage, VK_IMAGE_ASPECT_COLOR_BIT,
        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
        VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);

    m_lastSwapchainClearFrame = Device.dwFrame;
}

// ─────────────────────────────────────────────────────────────────────────────
// phase_accumulator — bind rt_Accumulator; clear it on the first call per frame
// ─────────────────────────────────────────────────────────────────────────────
void CRenderTarget::reset_light_marker(bool bResetStencil)
{
    dwLightMarkerID = 5;
    if (bResetStencil)
    {
        u32 Offset;
        float _w = float(Device.dwWidth);
        float _h = float(Device.dwHeight);
        u32 C = color_rgba(255, 255, 255, 255);
        float eps = 0;
        float _dw = 0.5f;
        float _dh = 0.5f;
        FVF::TL* pv = (FVF::TL*)RCache.Vertex.Lock(4, g_combine->vb_stride, Offset);
        pv->set(-_dw, _h - _dh, eps, 1.f, C, 0, 0);
        pv++;
        pv->set(-_dw, -_dh, eps, 1.f, C, 0, 0);
        pv++;
        pv->set(_w - _dw, _h - _dh, eps, 1.f, C, 0, 0);
        pv++;
        pv->set(_w - _dw, -_dh, eps, 1.f, C, 0, 0);
        pv++;
        RCache.Vertex.Unlock(4, g_combine->vb_stride);
        RCache.set_Element(s_occq->E[2]);
        RCache.set_Geometry(g_combine);
        RCache.Render(D3DPT_TRIANGLELIST, Offset, 0, 4, 0, 2);
    }
}

void CRenderTarget::increment_light_marker()
{
    dwLightMarkerID += 2;
    const u32 iMaxMarkerValue = 255;
    if (dwLightMarkerID > iMaxMarkerValue)
        reset_light_marker(true);
}

void CRenderTarget::phase_accumulator()
{
    if (!rt_Accumulator || !rt_Accumulator->pRT) return;
    m_bViewportOverride = false;

    if (dwAccumulatorClearMark != Device.dwFrame)
    {
        // First accumulator call this frame — force LOAD_OP_CLEAR via UNDEFINED layout
        dwAccumulatorClearMark = Device.dwFrame;
        rt_Accumulator->pRT->currentLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        
        u_setrt(rt_Accumulator, ref_rt(), ref_rt(), &pZB);
        RCache.set_RT(rt_Accumulator->pRT, 0);
        RCache.set_ZB(&pZB);

        reset_light_marker();

        RCache.set_Stencil(TRUE, D3DCMP_LESSEQUAL, 0x01, 0xff, 0x00);
        RCache.set_Z(FALSE); // Prevents depth testing against the scene, but allows stencil test
        RCache.set_CullMode(CULL_NONE);
        RCache.set_ColorWriteEnable();
    }
    else
    {
        // Fast path: already rendering to rt_Accumulator + pZB (consecutive lights)
        if (m_bRenderingPassActive &&
            RCache.get_RT(0) == rt_Accumulator->pRT &&
            RCache.get_ZB()  == &pZB)
        {
            return;
        }

        // Reopening rt_Accumulator with LOAD_OP_LOAD after a shadow-map pass closed it:
        // emit a same-layout color attachment barrier so prior writes are visible to LOAD/blend.
        VkCommandBuffer cmd = GetFrameCmd();
        if (m_bRenderingPassActive)
        {
            vkCmdEndRendering(cmd);
            m_bRenderingPassActive = false;
        }
        if (rt_Accumulator->pRT->currentLayout == VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL)
        {
            vk_TransitionImageLayout(
                cmd, rt_Accumulator->pRT->image, VK_IMAGE_ASPECT_COLOR_BIT,
                VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
        }

        u_setrt(rt_Accumulator, ref_rt(), ref_rt(), &pZB);
        RCache.set_RT(rt_Accumulator->pRT, 0);
        RCache.set_ZB(&pZB);
    }
}

void CRenderTarget::accum_point_geom_create()
{
    const u32 vCount = DU_SPHERE_NUMVERTEX;
    const u32 vSize  = 3 * 4;
    g_accum_point_vb = ResourceManager.CreateVertexBuffer(du_sphere_vertices, (VkDeviceSize)(vCount * vSize));

    const u32 iCount = DU_SPHERE_NUMFACES * 3;
    g_accum_point_ib = ResourceManager.CreateIndexBuffer(du_sphere_faces, (VkDeviceSize)(iCount * 2));
}

void CRenderTarget::accum_point_geom_destroy()
{
    _RELEASE(g_accum_point_ib);
    _RELEASE(g_accum_point_vb);
}

void CRenderTarget::accum_spot_geom_create()
{
    const u32 vCount = DU_CONE_NUMVERTEX;
    const u32 vSize  = 3 * 4;
    g_accum_spot_vb = ResourceManager.CreateVertexBuffer(du_cone_vertices, (VkDeviceSize)(vCount * vSize));

    const u32 iCount = DU_CONE_NUMFACES * 3;
    g_accum_spot_ib = ResourceManager.CreateIndexBuffer(du_cone_faces, (VkDeviceSize)(iCount * 2));
}

void CRenderTarget::accum_spot_geom_destroy()
{
    _RELEASE(g_accum_spot_ib);
    _RELEASE(g_accum_spot_vb);
}

void CRenderTarget::accum_omnip_geom_create()
{
    const u32 vCount = DU_SPHERE_PART_NUMVERTEX;
    const u32 vSize  = 3 * 4;
    g_accum_omnip_vb = ResourceManager.CreateVertexBuffer(du_sphere_part_vertices, (VkDeviceSize)(vCount * vSize));

    const u32 iCount = DU_SPHERE_PART_NUMFACES * 3;
    g_accum_omnip_ib = ResourceManager.CreateIndexBuffer(du_sphere_part_faces, (VkDeviceSize)(iCount * 2));
}

void CRenderTarget::accum_omnip_geom_destroy()
{
    _RELEASE(g_accum_omnip_ib);
    _RELEASE(g_accum_omnip_vb);
}

void CRenderTarget::draw_volume(class light* L)
{
    switch (L->flags.type)
    {
    case IRender_Light::REFLECTED:
    case IRender_Light::POINT:
        RCache.set_Geometry(g_accum_point);
        RCache.Render(D3DPT_TRIANGLELIST, 0, 0, DU_SPHERE_NUMVERTEX, 0, DU_SPHERE_NUMFACES);
        break;
    case IRender_Light::SPOT:
        RCache.set_Geometry(g_accum_spot);
        RCache.Render(D3DPT_TRIANGLELIST, 0, 0, DU_CONE_NUMVERTEX, 0, DU_CONE_NUMFACES);
        break;
    case IRender_Light::OMNIPART:
        RCache.set_Geometry(g_accum_omnipart);
        RCache.Render(D3DPT_TRIANGLELIST, 0, 0, DU_SPHERE_PART_NUMVERTEX, 0, DU_SPHERE_PART_NUMFACES);
        break;
    default:
        break;
    }
}

void CRenderTarget::u_compute_texgen_jitter(Fmatrix& m_Texgen_J)
{
    Fmatrix m_TexelAdjust =
    {
        0.5f,  0.0f, 0.0f, 0.0f,
        0.0f, -0.5f, 0.0f, 0.0f,
        0.0f,  0.0f, 1.0f, 0.0f,
        0.5f,  0.5f, 0.0f, 1.0f
    };
    m_Texgen_J.mul(m_TexelAdjust, RCache.m_ctx->xforms.m_wvp);

    float scale_X = float(Device.dwWidth)  / float(TEX_jitter);
    float scale_Y = float(Device.dwHeight) / float(TEX_jitter);
    m_TexelAdjust.scale(scale_X, scale_Y, 1.f);
    m_Texgen_J.mulA_44(m_TexelAdjust);
}

void CRenderTarget::accum_direct(u32 /*sub_phase*/)
{
    // Legacy fallback: clear accumulator to black and transition to SHADER_READ_ONLY.
    VkCommandBuffer cmd = GetFrameCmd();

    phase_accumulator();

    if (m_bRenderingPassActive)
    {
        vkCmdEndRendering(cmd);
        m_bRenderingPassActive = false;
    }

    if (rt_Accumulator && rt_Accumulator->pRT)
    {
        vk_TransitionImageLayout(
            cmd, rt_Accumulator->pRT->image, VK_IMAGE_ASPECT_COLOR_BIT,
            rt_Accumulator->pRT->currentLayout, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
            VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_2_SHADER_READ_BIT);
        rt_Accumulator->pRT->currentLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    }

    RCache.set_RT(nullptr, 0);
    RCache.set_ZB(nullptr);
}

void CRenderTarget::accum_point(class light* L)
{
    if (!L) return;
    phase_accumulator();
    RImplementation.stats.l_visible++;

    ref_shader shader = L->s_point;
    if (!shader)
        shader = s_accum_point;
    if (!shader || !s_accum_mask) return;

    // Common
    Fvector L_pos;
    float L_R = L->range * 0.95f;
    Fvector L_clr;
    L_clr.set(L->color.r, L->color.g, L->color.b);
    float L_spec = u_diffuse2s(L_clr);
    Device.mView.transform_tiny(L_pos, L->position);

    // Xforms
    RCache.set_xform_world(L->m_xform);
    RCache.set_xform_view(Device.mView);
    RCache.set_xform_project(Device.mProject);
    enable_scissor(L);
    enable_dbt_bounds(L);

    // ── Mask by stencil (Carmack's reverse) ──────────────────────────────
    RCache.set_Element(s_accum_mask->E[SE_MASK_POINT]);

    // Backfaces: if (1 <= stencil && zfail) stencil = light_id
    RCache.set_CullMode(CULL_CW);
    RCache.set_Stencil(TRUE, D3DCMP_LESSEQUAL, dwLightMarkerID, 0x01, 0xff,
                       D3DSTENCILOP_KEEP, D3DSTENCILOP_KEEP, D3DSTENCILOP_REPLACE);
    draw_volume(L);

    // Frontfaces: if (1 <= stencil && zfail) stencil = 0x1
    RCache.set_CullMode(CULL_CCW);
    RCache.set_Stencil(TRUE, D3DCMP_LESSEQUAL, 0x01, 0xff, 0xff,
                       D3DSTENCILOP_KEEP, D3DSTENCILOP_KEEP, D3DSTENCILOP_REPLACE);
    draw_volume(L);

    // ── Shade light volume ───────────────────────────────────────────────
    RCache.set_ColorWriteEnable();
    RCache.set_CullMode(CULL_CW);

    Fmatrix m_Texgen;
    u_compute_texgen_screen(m_Texgen);
    Fmatrix m_Texgen_J;
    u_compute_texgen_jitter(m_Texgen_J);

    {
        u32 _id = SE_L_UNSHADOWED;
        if (L->flags.bShadow)
        {
            bool bFullSize = (L->X.S.size == u32(RImplementation.o.smapsize));
            if (L->X.S.transluent) _id = SE_L_TRANSLUENT;
            else if (bFullSize)    _id = SE_L_FULLSIZE;
            else                   _id = SE_L_NORMAL;
        }
        RCache.set_Element(shader->E[_id]);

        RCache.set_c("Ldynamic_pos", L_pos.x, L_pos.y, L_pos.z, 1.f / (L_R * L_R));
        RCache.set_c("Ldynamic_color", L_clr.x, L_clr.y, L_clr.z, L_spec);
        RCache.set_c("m_texgen", m_Texgen);
        RCache.set_c("m_texgen_J", m_Texgen_J);
        RCache.set_c("sss_id", -1);

        RCache.set_CullMode(CULL_CW);
        RCache.set_Stencil(TRUE, D3DCMP_EQUAL, dwLightMarkerID, 0xff, 0x00);
        draw_volume(L);
    }

    increment_light_marker();
}

void CRenderTarget::phase_smap_spot_clear()
{
    m_bViewportOverride = false;
    VkCommandBuffer cmd = GetFrameCmd();
    if (m_bRenderingPassActive)
    {
        vkCmdEndRendering(cmd);
        m_bRenderingPassActive = false;
    }

    // WAR barrier: drain prior FRAGMENT_SHADER reads of rt_smap_depth (sun or previous spot batch)
    // before the upcoming shadow-map clear & depth writes.
    if (rt_smap_depth && rt_smap_depth->pZRT &&
        rt_smap_dsv.currentLayout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL)
    {
        VkImageAspectFlags smapAspect = VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT;
        vk_TransitionImageLayout(cmd, rt_smap_depth->pZRT->image, smapAspect,
            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
            VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
            VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
            VK_ACCESS_2_SHADER_READ_BIT,
            VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT);
    }

    // Force UNDEFINED so the first phase_smap_spot() in this batch clears the full atlas to 1.0
    rt_smap_dsv.currentLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (rt_smap_depth && rt_smap_depth->pZRT)
        rt_smap_depth->pZRT->currentLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (rt_smap_surf && rt_smap_surf->pRT)
        rt_smap_surf->pRT->currentLayout = VK_IMAGE_LAYOUT_UNDEFINED;
}

void CRenderTarget::phase_smap_spot(class light* L)
{
    if (!L || !rt_smap_surf || !rt_smap_depth) return;

    const int32_t  sx  = (int32_t)L->X.S.posX + 1;
    const int32_t  sy  = (int32_t)L->X.S.posY + 1;
    const uint32_t dim = (L->X.S.size > 2) ? (L->X.S.size - 2) : 1;

    // Inverted-Y Vulkan viewport matching DX11 TopLeft=(sx, sy), Size=(dim, dim)
    m_overrideViewport.x        = (float)sx;
    m_overrideViewport.y        = (float)(sy + (int32_t)dim);
    m_overrideViewport.width    = (float)dim;
    m_overrideViewport.height   = -(float)dim;
    m_overrideViewport.minDepth = 0.0f;
    m_overrideViewport.maxDepth = 1.0f;

    m_overrideScissor.offset = { sx, sy };
    m_overrideScissor.extent = { dim, dim };
    m_bViewportOverride      = true;

    VkCommandBuffer cmd = GetFrameCmd();
    if (m_bRenderingPassActive &&
        RCache.get_ZB()  == &rt_smap_dsv &&
        RCache.get_RT(0) == rt_smap_surf->pRT)
    {
        // Already inside the spot shadow atlas pass — just move viewport/scissor to next cell
        vkCmdSetViewport(cmd, 0, 1, &m_overrideViewport);
        vkCmdSetScissor(cmd, 0, 1, &m_overrideScissor);
    }
    else
    {
        u_setrt(rt_smap_surf, ref_rt(), ref_rt(), &rt_smap_dsv);
        RCache.set_RT(rt_smap_surf->pRT, 0);
        RCache.set_ZB(&rt_smap_dsv);
    }

    RCache.set_CullMode(CULL_CCW);
    RCache.set_Stencil(FALSE);
    RCache.set_ColorWriteEnable(FALSE);
    RCache.set_Z(TRUE);
    RCache.set_ZWrite(TRUE);
    RCache.set_ZFunc(D3DCMP_LESSEQUAL);
}

void CRenderTarget::phase_smap_spot_begin_secondary()
{
    if (!rt_smap_surf || !rt_smap_surf->pRT || !rt_smap_depth) return;

    m_bViewportOverride = false;
    VkCommandBuffer cmd = GetFrameCmd();
    if (m_bRenderingPassActive)
    {
        vkCmdEndRendering(cmd);
        m_bRenderingPassActive = false;
    }

    const u32 smapW = rt_smap_surf->pRT->width;
    const u32 smapH = rt_smap_surf->pRT->height;
    u_setrt(smapW, smapH,
        rt_smap_surf->pRT,
        nullptr, nullptr,
        &rt_smap_dsv,
        VK_RENDERING_CONTENTS_SECONDARY_COMMAND_BUFFERS_BIT);

    RCache.set_RT(rt_smap_surf->pRT, 0);
    RCache.set_ZB(&rt_smap_dsv);

    RCache.set_CullMode(CULL_CCW);
    RCache.set_Stencil(FALSE);
    RCache.set_ColorWriteEnable(FALSE);
    RCache.set_Z(TRUE);
    RCache.set_ZWrite(TRUE);
    RCache.set_ZFunc(D3DCMP_LESSEQUAL);
}

void CRenderTarget::accum_spot(class light* L)
{
    if (!L) return;

    // If this light samples the spot shadow atlas and the atlas is still in
    // DEPTH_STENCIL_ATTACHMENT_OPTIMAL, close the smap pass and transition to SHADER_READ_ONLY.
    if (L->flags.bShadow && rt_smap_depth && rt_smap_depth->pZRT &&
        rt_smap_dsv.currentLayout != VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL)
    {
        m_bViewportOverride = false;
        VkCommandBuffer cmd = GetFrameCmd();
        if (m_bRenderingPassActive)
        {
            vkCmdEndRendering(cmd);
            m_bRenderingPassActive = false;
        }

        VkImageAspectFlags smapAspect = VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT;
        vk_TransitionImageLayout(cmd, rt_smap_depth->pZRT->image, smapAspect,
            rt_smap_dsv.currentLayout, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
            VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT, VK_ACCESS_2_SHADER_READ_BIT);
        rt_smap_depth->pZRT->currentLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        rt_smap_dsv.currentLayout          = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

        if (rt_smap_surf && rt_smap_surf->pRT && rt_smap_surf->pRT->image &&
            rt_smap_surf->pRT->currentLayout == VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL)
        {
            vk_TransitionImageLayout(cmd, rt_smap_surf->pRT->image, VK_IMAGE_ASPECT_COLOR_BIT,
                VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
        }
    }

    phase_accumulator();
    RImplementation.stats.l_visible++;

    ref_shader shader;
    if (IRender_Light::OMNIPART == L->flags.type)
    {
        shader = L->s_point;
        if (!shader) shader = s_accum_point;
    }
    else
    {
        shader = L->s_spot;
        if (!shader) shader = s_accum_spot;
    }
    if (!shader || !s_accum_mask) return;

    // ── Mask by stencil (Carmack's reverse) ──────────────────────────────
    {
        RCache.set_xform_world(L->m_xform);
        RCache.set_xform_view(Device.mView);
        RCache.set_xform_project(Device.mProject);
        enable_scissor(L);
        enable_dbt_bounds(L);

        RCache.set_Element(s_accum_mask->E[SE_MASK_SPOT]);

        // Backfaces: if (stencil >= 1 && zfail) stencil = light_id
        RCache.set_CullMode(CULL_CW);
        RCache.set_Stencil(TRUE, D3DCMP_LESSEQUAL, dwLightMarkerID, 0x01, 0xff,
                           D3DSTENCILOP_KEEP, D3DSTENCILOP_KEEP, D3DSTENCILOP_REPLACE);
        draw_volume(L);

        // Frontfaces: if (stencil >= light_id && zfail) stencil = 0x1
        RCache.set_CullMode(CULL_CCW);
        RCache.set_Stencil(TRUE, D3DCMP_LESSEQUAL, 0x01, 0xff, 0xff,
                           D3DSTENCILOP_KEEP, D3DSTENCILOP_KEEP, D3DSTENCILOP_REPLACE);
        draw_volume(L);
    }

    // ── Shade light volume ───────────────────────────────────────────────
    RCache.set_ColorWriteEnable();
    RCache.set_CullMode(CULL_CW);

    Fmatrix m_Texgen;
    u_compute_texgen_screen(m_Texgen);
    Fmatrix m_Texgen_J;
    u_compute_texgen_jitter(m_Texgen_J);

    // Shadow xform + projective lmap xform
    Fmatrix m_Shadow, m_Lmap;
    {
        float smapsize   = float(RImplementation.o.smapsize);
        float fTexelOffs = 0.5f / smapsize;
        float view_dim   = float(L->X.S.size - 2) / smapsize;
        float view_sx    = float(L->X.S.posX + 1) / smapsize;
        float view_sy    = float(L->X.S.posY + 1) / smapsize;
        float fRange     = 1.f * ps_r2_ls_depth_scale;
        float fBias      = ps_r2_ls_depth_bias;
        Fmatrix m_TexelAdjust = {
            view_dim / 2.f,  0.0f,            0.0f,   0.0f,
            0.0f,           -view_dim / 2.f,  0.0f,   0.0f,
            0.0f,            0.0f,            fRange, 0.0f,
            view_dim / 2.f + view_sx + fTexelOffs,
            view_dim / 2.f + view_sy + fTexelOffs,
            fBias, 1.0f
        };

        Fmatrix xf_view = L->X.S.view;
        Fmatrix xf_project;
        xf_project.mul(m_TexelAdjust, L->X.S.project);
        m_Shadow.mul(xf_view, Device.mInvView);
        m_Shadow.mulA_44(xf_project);

        view_dim = 1.f;
        view_sx  = 0.f;
        view_sy  = 0.f;
        Fmatrix m_TexelAdjust2 = {
            view_dim / 2.f,  0.0f,            0.0f,   0.0f,
            0.0f,           -view_dim / 2.f,  0.0f,   0.0f,
            0.0f,            0.0f,            fRange, 0.0f,
            view_dim / 2.f + view_sx + fTexelOffs,
            view_dim / 2.f + view_sy + fTexelOffs,
            fBias, 1.0f
        };

        xf_project.mul(m_TexelAdjust2, L->X.S.project);
        m_Lmap.mul(xf_view, Device.mInvView);
        m_Lmap.mulA_44(xf_project);
    }

    Fvector L_clr, L_pos;
    L_clr.set(L->color.r, L->color.g, L->color.b);
    L_clr.mul(L->get_LOD());
    float L_spec = u_diffuse2s(L_clr);
    Device.mView.transform_tiny(L_pos, L->position);

    {
        u32 _id = SE_L_UNSHADOWED;
        if (L->flags.bShadow)
        {
            bool bFullSize = (L->X.S.size == u32(RImplementation.o.smapsize));
            if (L->X.S.transluent) _id = SE_L_TRANSLUENT;
            else if (bFullSize)    _id = SE_L_FULLSIZE;
            else                   _id = SE_L_NORMAL;
        }
        else
        {
            m_Shadow = m_Lmap;
        }
        RCache.set_Element(shader->E[_id]);

        RCache.set_CullMode(CULL_CW);

        float att_R      = L->range * 0.95f;
        float att_factor = 1.f / (att_R * att_R);
        RCache.set_c("Ldynamic_pos", L_pos.x, L_pos.y, L_pos.z, att_factor);
        RCache.set_c("Ldynamic_color", L_clr.x, L_clr.y, L_clr.z, L_spec);
        RCache.set_c("m_texgen", m_Texgen);
        RCache.set_c("m_texgen_J", m_Texgen_J);
        RCache.set_c("m_shadow", m_Shadow);
        RCache.set_ca("m_lmap", 0, m_Lmap._11, m_Lmap._21, m_Lmap._31, m_Lmap._41);
        RCache.set_ca("m_lmap", 1, m_Lmap._12, m_Lmap._22, m_Lmap._32, m_Lmap._42);
        RCache.set_c("sss_id", -1);

        RCache.set_Stencil(TRUE, D3DCMP_LESSEQUAL, dwLightMarkerID, 0xff, 0x00);
        draw_volume(L);
    }

    increment_light_marker();
}

void CRenderTarget::phase_smap_direct(class light* L, u32 sub_phase, VkRenderingFlags flags)
{
    m_bViewportOverride = false;
    if (strstr(Core.Params, "-pb_no_smap")) {
    // Skip the smap pass entirely — just end any active pass and bail.
    VkCommandBuffer c = GetFrameCmd();
    if (m_bRenderingPassActive) { vkCmdEndRendering(c); m_bRenderingPassActive = false; }
    return;
}

    VkCommandBuffer cmd = GetFrameCmd();
    if (m_bRenderingPassActive) { vkCmdEndRendering(cmd); m_bRenderingPassActive = false; }

    // Force LOAD_OP_CLEAR: depth=1.0, color=1.0 (R32F "far")
    rt_smap_surf->pRT->currentLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    rt_smap_dsv.currentLayout        = VK_IMAGE_LAYOUT_UNDEFINED;

    const u32 smapW = rt_smap_surf->pRT->width;   // 2048
    const u32 smapH = rt_smap_surf->pRT->height;  // 2048
    u_setrt(smapW, smapH,
        rt_smap_surf->pRT,
        nullptr, nullptr,
        &rt_smap_dsv, flags);

    RCache.set_RT(rt_smap_surf->pRT, 0);
    RCache.set_ZB(&rt_smap_dsv);

    // Shadow pass state: front-face cull off / depth write ON / no stencil
    RCache.set_CullMode(CULL_CCW);
    RCache.set_Stencil(FALSE);
    RCache.set_ColorWriteEnable();
    RCache.set_Z(TRUE);                  // re-enable depth TEST (accumulator's phase left it FALSE)
    RCache.set_ZWrite(TRUE);             // re-enable depth WRITE so the shadow map is populated
    RCache.set_ZFunc(D3DCMP_LESSEQUAL);  // ensure a sane compare (optional, matches shadow convention)

    // Viewport and Scissor are now handled centrally in vk_EnsureRenderPassActive
    // when the dynamic pass is actually opened on the first draw call.
}

void CRenderTarget::phase_smap_direct_end_secondary()
{
    if (!m_bRenderingPassActive)
        return;

    VkCommandBuffer cmd = GetFrameCmd();
    vkCmdEndRendering(cmd);
    m_bRenderingPassActive = false;

    // Separate dynamic-rendering scopes have no implicit dependency; if grass/tsh
    // reopen the smap with LOAD, their writes must be ordered after the workers'.
    vk_TransitionImageLayout(cmd, rt_smap_surf->pRT->image, VK_IMAGE_ASPECT_COLOR_BIT,
        VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
        VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);

    const bool fmtHasStencil =
        (rt_smap_dsv.format == VK_FORMAT_D24_UNORM_S8_UINT  ||
         rt_smap_dsv.format == VK_FORMAT_D32_SFLOAT_S8_UINT ||
         rt_smap_dsv.format == VK_FORMAT_D16_UNORM_S8_UINT);
    vk_TransitionImageLayout(cmd, rt_smap_dsv.image,
        VK_IMAGE_ASPECT_DEPTH_BIT | (fmtHasStencil ? VK_IMAGE_ASPECT_STENCIL_BIT : 0u),
        VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
        VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
        VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
        VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
        VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT);

    // Primary bound state is undefined after vkCmdExecuteCommands: drop the cache
    // (including dynamic state) and restore front-face + smap targets/state.
    RCache.InvalidateCtx();
    g_vkCmdSetFrontFace(cmd, VK_FRONT_FACE_CLOCKWISE);
    RCache.set_RT(rt_smap_surf->pRT, 0);
    RCache.set_ZB(&rt_smap_dsv);
    RCache.set_CullMode(CULL_CCW);
    RCache.set_Stencil(FALSE);
    RCache.set_ColorWriteEnable();
    RCache.set_Z(TRUE);
    RCache.set_ZWrite(TRUE);
    RCache.set_ZFunc(D3DCMP_LESSEQUAL);
}

void CRenderTarget::phase_smap_copy_to_cache(u32 cascade_ind)
{
    if (cascade_ind >= CHW::VK_SMAP_MAX_CASCADES || strstr(Core.Params, "-pb_no_smap"))
        return;

    VkCommandBuffer cmd = GetFrameCmd();
    if (m_bRenderingPassActive) { vkCmdEndRendering(cmd); m_bRenderingPassActive = false; }

    const u32 smapW = rt_smap_surf->pRT->width;
    const u32 smapH = rt_smap_surf->pRT->height;

    if (!rt_smap_static_cache[cascade_ind])
    {
        string64 name;
        xr_sprintf(name, "$user$smap_static_cache_%u", cascade_ind);
        rt_smap_static_cache[cascade_ind].create(name, smapW, smapH, D3DFMT_D24X8);
    }

    VkDSVWrapper* cacheDsv = static_cast<VkDSVWrapper*>(rt_smap_static_cache[cascade_ind]->pZRT);
    if (!cacheDsv || !cacheDsv->image || !rt_smap_dsv.image)
        return;

    const bool fmtHasStencil =
        (rt_smap_dsv.format == VK_FORMAT_D24_UNORM_S8_UINT  ||
         rt_smap_dsv.format == VK_FORMAT_D32_SFLOAT_S8_UINT ||
         rt_smap_dsv.format == VK_FORMAT_D16_UNORM_S8_UINT);
    const VkImageAspectFlags depthAspect = VK_IMAGE_ASPECT_DEPTH_BIT | (fmtHasStencil ? VK_IMAGE_ASPECT_STENCIL_BIT : 0u);

    // Transition live smap depth -> TRANSFER_SRC
    vk_TransitionImageLayout(cmd, rt_smap_dsv.image, depthAspect,
        rt_smap_dsv.currentLayout, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
        VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
        VK_PIPELINE_STAGE_2_TRANSFER_BIT,
        VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
        VK_ACCESS_2_TRANSFER_READ_BIT);

    // Transition cache depth -> TRANSFER_DST (discard previous contents)
    const VkPipelineStageFlags2 cacheSrcStage = (cacheDsv->currentLayout == VK_IMAGE_LAYOUT_UNDEFINED)
        ? VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT
        : VK_PIPELINE_STAGE_2_TRANSFER_BIT;
    const VkAccessFlags2 cacheSrcAccess = (cacheDsv->currentLayout == VK_IMAGE_LAYOUT_UNDEFINED)
        ? 0
        : VK_ACCESS_2_TRANSFER_READ_BIT;
    vk_TransitionImageLayout(cmd, cacheDsv->image, depthAspect,
        VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        cacheSrcStage, VK_PIPELINE_STAGE_2_TRANSFER_BIT,
        cacheSrcAccess, VK_ACCESS_2_TRANSFER_WRITE_BIT);

    VkImageCopy region{};
    region.srcSubresource.aspectMask     = depthAspect;
    region.srcSubresource.mipLevel       = 0;
    region.srcSubresource.baseArrayLayer = 0;
    region.srcSubresource.layerCount     = 1;
    region.dstSubresource                = region.srcSubresource;
    region.extent                        = { smapW, smapH, 1 };

    vkCmdCopyImage(cmd,
        rt_smap_dsv.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
        cacheDsv->image,   VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        1, &region);

    // Cache stays in TRANSFER_SRC_OPTIMAL for subsequent cache-hit copies
    vk_TransitionImageLayout(cmd, cacheDsv->image, depthAspect,
        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
        VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_PIPELINE_STAGE_2_TRANSFER_BIT,
        VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
    cacheDsv->currentLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;

    // Live smap depth returns to DEPTH_STENCIL_ATTACHMENT_OPTIMAL so dynamic casters can LOAD on top
    vk_TransitionImageLayout(cmd, rt_smap_dsv.image, depthAspect,
        VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
        VK_PIPELINE_STAGE_2_TRANSFER_BIT,
        VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
        VK_ACCESS_2_TRANSFER_READ_BIT,
        VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT);
    rt_smap_dsv.currentLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
}

void CRenderTarget::phase_smap_load_from_cache(u32 cascade_ind)
{
    if (cascade_ind >= CHW::VK_SMAP_MAX_CASCADES || strstr(Core.Params, "-pb_no_smap"))
        return;

    VkCommandBuffer cmd = GetFrameCmd();
    if (m_bRenderingPassActive) { vkCmdEndRendering(cmd); m_bRenderingPassActive = false; }

    if (!rt_smap_static_cache[cascade_ind])
        return;

    VkDSVWrapper* cacheDsv = static_cast<VkDSVWrapper*>(rt_smap_static_cache[cascade_ind]->pZRT);
    if (!cacheDsv || !cacheDsv->image || !rt_smap_dsv.image)
        return;

    const u32 smapW = rt_smap_surf->pRT->width;
    const u32 smapH = rt_smap_surf->pRT->height;

    const bool fmtHasStencil =
        (rt_smap_dsv.format == VK_FORMAT_D24_UNORM_S8_UINT  ||
         rt_smap_dsv.format == VK_FORMAT_D32_SFLOAT_S8_UINT ||
         rt_smap_dsv.format == VK_FORMAT_D16_UNORM_S8_UINT);
    const VkImageAspectFlags depthAspect = VK_IMAGE_ASPECT_DEPTH_BIT | (fmtHasStencil ? VK_IMAGE_ASPECT_STENCIL_BIT : 0u);

    // Order after any prior fragment shader reads or depth writes on rt_smap_depth, discard old contents
    vk_TransitionImageLayout(cmd, rt_smap_dsv.image, depthAspect,
        VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
        VK_PIPELINE_STAGE_2_TRANSFER_BIT,
        0, VK_ACCESS_2_TRANSFER_WRITE_BIT);

    VkImageCopy region{};
    region.srcSubresource.aspectMask     = depthAspect;
    region.srcSubresource.mipLevel       = 0;
    region.srcSubresource.baseArrayLayer = 0;
    region.srcSubresource.layerCount     = 1;
    region.dstSubresource                = region.srcSubresource;
    region.extent                        = { smapW, smapH, 1 };

    vkCmdCopyImage(cmd,
        cacheDsv->image,   VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
        rt_smap_dsv.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        1, &region);

    // Transition live smap depth -> DEPTH_STENCIL_ATTACHMENT_OPTIMAL (ready for LOAD or accum transition)
    vk_TransitionImageLayout(cmd, rt_smap_dsv.image, depthAspect,
        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
        VK_PIPELINE_STAGE_2_TRANSFER_BIT,
        VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
        VK_ACCESS_2_TRANSFER_WRITE_BIT,
        VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT);
    rt_smap_dsv.currentLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;

    // Keep rt_smap_surf in COLOR_ATTACHMENT_OPTIMAL if no dynamic pass opens later (accum_direct_cascade expects it)
    if (rt_smap_surf && rt_smap_surf->pRT && rt_smap_surf->pRT->currentLayout != VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL)
    {
        vk_TransitionImageLayout(cmd, rt_smap_surf->pRT->image, VK_IMAGE_ASPECT_COLOR_BIT,
            VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
            0, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
        rt_smap_surf->pRT->currentLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    }
}

void CRenderTarget::phase_smap_direct_resume(VkRenderingFlags flags)
{
    if (strstr(Core.Params, "-pb_no_smap"))
    {
        VkCommandBuffer c = GetFrameCmd();
        if (m_bRenderingPassActive) { vkCmdEndRendering(c); m_bRenderingPassActive = false; }
        return;
    }

    VkCommandBuffer cmd = GetFrameCmd();
    if (m_bRenderingPassActive) { vkCmdEndRendering(cmd); m_bRenderingPassActive = false; }

    // Keep rt_smap_dsv in DEPTH_STENCIL_ATTACHMENT_OPTIMAL so u_setrt opens with LOAD_OP_LOAD
    rt_smap_surf->pRT->currentLayout = VK_IMAGE_LAYOUT_UNDEFINED;

    const u32 smapW = rt_smap_surf->pRT->width;
    const u32 smapH = rt_smap_surf->pRT->height;
    u_setrt(smapW, smapH,
        rt_smap_surf->pRT,
        nullptr, nullptr,
        &rt_smap_dsv, flags);

    RCache.set_RT(rt_smap_surf->pRT, 0);
    RCache.set_ZB(&rt_smap_dsv);

    RCache.set_CullMode(CULL_CCW);
    RCache.set_Stencil(FALSE);
    RCache.set_ColorWriteEnable();
    RCache.set_Z(TRUE);
    RCache.set_ZWrite(TRUE);
    RCache.set_ZFunc(D3DCMP_LESSEQUAL);
}

void CRenderTarget::u_compute_texgen_screen(Fmatrix& m_Texgen)
{
    Fmatrix m_TexelAdjust =
    {
        0.5f,  0.0f, 0.0f, 0.0f,
        0.0f, -0.5f, 0.0f, 0.0f,
        0.0f,  0.0f, 1.0f, 0.0f,
        0.5f,  0.5f, 0.0f, 1.0f
    };
    m_Texgen.mul(m_TexelAdjust, RCache.m_ctx->xforms.m_wvp);
}

void CRenderTarget::accum_direct_cascade(u32 sub_phase, const Fmatrix& xf, const Fmatrix& xfPrev, float bias)
{
    if (strstr(Core.Params, "-pb_no_accum")) {
        VkCommandBuffer c = GetFrameCmd();
        if (m_bRenderingPassActive) { vkCmdEndRendering(c); m_bRenderingPassActive = false; }
        return;
    }

    VkCommandBuffer cmd = GetFrameCmd();
    if (m_bRenderingPassActive) { vkCmdEndRendering(cmd); m_bRenderingPassActive = false; }

    string64 cascadeName;
    xr_sprintf(cascadeName, "Sun Accum Direct Cascade #%u", sub_phase);
    vk_ScopedPass passCascade(cmd, cascadeName, vk_colors::Lighting);

    // Sun shader samples s_smap = rt_smap_depth. Transition the DEPTH image to a
    // read-only layout after the smap write pass.
    if (rt_smap_depth && rt_smap_depth->pZRT)
    {
        VkImageAspectFlags smapAspect = VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT;
        vk_TransitionImageLayout(cmd, rt_smap_depth->pZRT->image,
            smapAspect,
            rt_smap_dsv.currentLayout, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
            VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT, VK_ACCESS_2_SHADER_READ_BIT);
        rt_smap_depth->pZRT->currentLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        rt_smap_dsv.currentLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    }

    // Drain THIS cascade's smap_surf color writes so the NEXT cascade's
    // phase_smap_direct layout transition (which forces oldLayout=UNDEFINED and
    // thus severs the availability chain) is correctly ordered after them.
    if (rt_smap_surf && rt_smap_surf->pRT && rt_smap_surf->pRT->image)
    {
        vk_TransitionImageLayout(cmd, rt_smap_surf->pRT->image,
            VK_IMAGE_ASPECT_COLOR_BIT,
            VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
            VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
            VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
            VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
        // Layout unchanged; next phase_smap_direct will force it to UNDEFINED for LOAD_OP_CLEAR.
    }

    phase_accumulator();

    light* fuckingsun = (light*)RImplementation.Lights.sun_adapted._get();
    if (!fuckingsun) return; // Null guard against early level spawns

    u32 Offset;
    u32 C = color_rgba(255, 255, 255, 255);
    Fvector L_dir, L_clr;
    L_clr.set(fuckingsun->color.r, fuckingsun->color.g, fuckingsun->color.b);
    Device.mView.transform_dir(L_dir, fuckingsun->direction);
    L_dir.normalize();

    // 1. Masking Phase (SE_SUN_NEAR only)
    if (SE_SUN_NEAR == sub_phase)
    {
        RCache.set_CullMode(CULL_NONE);
        
        u32 Offset;
        float _w = float(Device.dwWidth);
        float _h = float(Device.dwHeight);
        Fvector2 p0, p1;
        p0.set(.5f / _w, .5f / _h);
        p1.set((_w + .5f) / _w, (_h + .5f) / _h);
        float d_Z = EPS_S, d_W = 1.f;
        u32 C = color_rgba(255, 255, 255, 255);

        FVF::TL* pv = (FVF::TL*)RCache.Vertex.Lock(4, g_combine->vb_stride, Offset);
        pv->set(EPS, float(_h + EPS), d_Z, d_W, C, p0.x, p1.y); pv++;
        pv->set(EPS, EPS, d_Z, d_W, C, p0.x, p0.y); pv++;
        pv->set(float(_w + EPS), float(_h + EPS), d_Z, d_W, C, p1.x, p1.y); pv++;
        pv->set(float(_w + EPS), EPS, d_Z, d_W, C, p1.x, p0.y); pv++;
        RCache.Vertex.Unlock(4, g_combine->vb_stride);
        RCache.set_Geometry(g_combine);

        float intensity = 0.3f * fuckingsun->color.r + 0.48f * fuckingsun->color.g + 0.22f * fuckingsun->color.b;
        Fvector dir = L_dir;
        dir.normalize().mul(-_sqrt(intensity + EPS));
        RCache.set_Element(s_accum_mask->E[SE_MASK_DIRECT]);
        RCache.set_c("Ldynamic_dir", dir.x, dir.y, dir.z, 0);

        RCache.set_ColorWriteEnable(FALSE); // MASK PASS MUST NOT WRITE COLOR!
        RCache.set_Stencil(TRUE, D3DCMP_LESSEQUAL, dwLightMarkerID, 0x01, 0x7f, D3DSTENCILOP_KEEP, D3DSTENCILOP_REPLACE, D3DSTENCILOP_KEEP);
        RCache.Render(D3DPT_TRIANGLELIST, Offset, 0, 4, 0, 2);
        RCache.set_ColorWriteEnable(); // RESTORE FOR LIGHTING PASS
    }

    // 2. Main Scene Lighting Phase (3D cascade cuboid + depth clipping + stencil isolation)
    // phase_accumulator() removed: Do not close and reopen the Vulkan rendering pass here!
    RCache.set_ColorWriteEnable();

    // recalculate d_Z to perform depth-clipping (used by HUD quad in step 3)
    Fvector center_pt;
    center_pt.mad(Device.vCameraPosition, Device.vCameraDirection, ps_r2_sun_near);
    Device.mFullTransform.transform(center_pt);
    float d_Z = center_pt.z;

    const float fRange = (SE_SUN_NEAR == sub_phase) ? ps_r2_sun_depth_near_scale : ps_r2_sun_depth_far_scale;
    const float fBias  = bias; // Per-cascade scaled bias from R_sun.cpp (matches DX11)
    Fmatrix m_TexelAdjust = {
        0.5f,  0.0f,  0.0f,   0.0f,
        0.0f, -0.5f,  0.0f,   0.0f,
        0.0f,  0.0f,  fRange, 0.0f,
        0.5f,  0.5f,  fBias,  1.0f
    };

    FPU::m64r();
    Fmatrix xf_project;
    xf_project.mul(m_TexelAdjust, fuckingsun->X.D.combine);
    Fmatrix m_shadow_adj;
    m_shadow_adj.mul(xf_project, Device.mInvView);

    if ((SE_SUN_FAR == sub_phase) && (RImplementation.o.HW_smap))
    {
        Fvector tsm_bias;
        tsm_bias.mul(L_dir, ps_r2_sun_tsm_bias);
        Fmatrix bias_t;
        bias_t.translate(tsm_bias);
        m_shadow_adj.mulB_44(bias_t);
    }
    FPU::m24r();
    
    // clouds xform
    Fmatrix m_clouds_shadow;
    {
        static float w_shift = 0;
        Fmatrix m_xform;
        Fvector direction = fuckingsun->direction;
        float w_dir = g_pGamePersistent->Environment().CurrentEnv->wind_direction;
        float w_speed = g_pGamePersistent->Environment().CurrentEnv->wind_velocity * 0.001f;
        clamp(w_speed, 0.1f, 1.0f);
        Fvector normal;
        normal.setHP(-w_dir, 0);
        w_shift -= 0.005f * w_speed * Device.fTimeDelta;
        Fvector position;
        position.set(0, 0, 0);
        m_xform.build_camera_dir(position, direction, normal);
        Fvector localnormal;
        m_xform.transform_dir(localnormal, normal);
        localnormal.normalize();
        m_clouds_shadow.mul(m_xform, Device.mInvView);
        m_xform.scale(0.002f, 0.002f, 1.f);
        m_clouds_shadow.mulA_44(m_xform);
        m_xform.translate(localnormal.mul(w_shift));
        m_clouds_shadow.mulA_44(m_xform);
    }

    const bool b_far_fullscreen = (sub_phase == SE_SUN_FAR) && !ps_r2_ls_flags_ext.is(R2FLAGEXT_SUN_ZCULLING);

    // Compute texgen matrix for screen-space UV projection
    Fmatrix m_Texgen;
    m_Texgen.identity();
    RCache.set_xform_world(m_Texgen);
    if (b_far_fullscreen)
    {
        RCache.set_xform_view(Fidentity);
        RCache.set_xform_project(Fidentity);
    }
    else
    {
        RCache.set_xform_view(Device.mView);
        RCache.set_xform_project(Device.mProject);
    }
    u_compute_texgen_screen(m_Texgen);

    // Build 3D cascade frustum cuboid (or fullscreen quad for SE_SUN_FAR without z-culling)
    static const Fvector3 cuboid_corners[8] = {
        {-1, -1, 0.7f}, {-1, -1, +1.0f},
        {-1, +1, +1.0f}, {-1, +1, 0.7f},
        {+1, +1, +1.0f}, {+1, +1, 0.7f},
        {+1, -1, +1.0f}, {+1, -1, 0.7f}
    };
    static const u16 cuboid_facetable[16][3] = {
        {3, 2, 1}, {3, 1, 0},
        {7, 6, 5}, {5, 6, 4},
        {3, 5, 2}, {4, 2, 5},
        {1, 6, 7}, {7, 0, 1},
        {5, 3, 0}, {7, 5, 0},
        {1, 4, 6}, {2, 4, 1},
    };

    u32 i_offset = 0;
    u32 v_count = 8;
    u32 p_count = 16;
    if (b_far_fullscreen)
    {
        static const u16 quad_indices[6] = { 0, 1, 2, 0, 2, 3 };
        u16* pib = RCache.Index.Lock(6, i_offset);
        CopyMemory(pib, quad_indices, sizeof(quad_indices));
        RCache.Index.Unlock(6);

        Fvector4* pv = (Fvector4*)RCache.Vertex.Lock(4, g_combine_cuboid.stride(), Offset);
        pv->set(-1.f, -1.f, 0.f, 1.f); pv++;
        pv->set(-1.f,  1.f, 0.f, 1.f); pv++;
        pv->set( 1.f,  1.f, 0.f, 1.f); pv++;
        pv->set( 1.f, -1.f, 0.f, 1.f); pv++;
        RCache.Vertex.Unlock(4, g_combine_cuboid.stride());

        v_count = 4;
        p_count = 2;
    }
    else
    {
        u16* pib = RCache.Index.Lock(sizeof(cuboid_facetable) / sizeof(u16), i_offset);
        CopyMemory(pib, &cuboid_facetable, sizeof(cuboid_facetable));
        RCache.Index.Unlock(sizeof(cuboid_facetable) / sizeof(u16));

        u32 ver_count = sizeof(cuboid_corners) / sizeof(Fvector3);
        Fvector4* pv = (Fvector4*)RCache.Vertex.Lock(ver_count, g_combine_cuboid.stride(), Offset);

        Fmatrix inv_XDcombine;
        if (sub_phase == SE_SUN_FAR)
            inv_XDcombine.invert(xfPrev);
        else
            inv_XDcombine.invert(xf);

        for (u32 i = 0; i < ver_count; ++i)
        {
            Fvector3 c = cuboid_corners[i];
            if ((ps_r2_sun_cascade_ext || ps_r2_sun_cascade_stable) && c.z < 0.99f)
                c.z = 0.0f;
            Fvector3 tmp_vec;
            inv_XDcombine.transform(tmp_vec, c);
            pv->set(tmp_vec.x, tmp_vec.y, tmp_vec.z, 1.f);
            pv++;
        }
        RCache.Vertex.Unlock(ver_count, g_combine_cuboid.stride());
    }
    
    float VertTan = -1.0f * tanf(deg2rad(Device.fFOV / 2.0f));
    float HorzTan = -VertTan / Device.fASPECT;

    RCache.set_Geometry(g_combine_cuboid);
    RCache.set_Element(s_accum_direct->E[sub_phase]);
    RCache.set_CullMode(b_far_fullscreen ? CULL_NONE : CULL_CCW);
    RCache.set_Z(TRUE);
    RCache.set_ZWrite(FALSE);

    RCache.set_c("m_texgen", m_Texgen);
    RCache.set_c("m_shadow", m_shadow_adj);
    RCache.set_c("m_sunmask", m_clouds_shadow);
    RCache.set_c("Ldynamic_dir", L_dir.x, L_dir.y, L_dir.z, 0);
    RCache.set_c("Ldynamic_color", L_clr.x, L_clr.y, L_clr.z, u_diffuse2s(L_clr));
    RCache.set_c("pos_decompression_params", HorzTan, VertTan, (2.0f * HorzTan) / (float)Device.dwWidth, (2.0f * VertTan) / (float)Device.dwHeight);
    RCache.set_c("pos_decompression_params2", (float)Device.dwWidth, (float)Device.dwHeight, 1.0f / (float)Device.dwWidth, 1.0f / (float)Device.dwHeight);

    if (sub_phase == SE_SUN_FAR)
    {
        Fvector3 view_viewspace;
        view_viewspace.set(0, 0, 1);

        m_shadow_adj.transform_dir(view_viewspace);
        Fvector4 view_projlightspace;
        view_projlightspace.set(view_viewspace.x, view_viewspace.y, 0, 0);
        if (view_projlightspace.magnitude() > EPS)
            view_projlightspace.normalize();
        else
            view_projlightspace.set(0, 1, 0, 0);

        RCache.set_c("view_shadow_proj", view_projlightspace);

        // Stable far cascade (R_sun.cpp): camera-centred box of width 2*size (radius R = size), fade over [0.85R, R]
        const xr_vector<sun::cascade>& cascades = RImplementation.m_sun_cascades;
        if (ps_r2_sun_cascade_stable && !cascades.empty())
        {
            const float R = cascades.back().size;
            RCache.set_c("sun_far_fade", 0.85f * R, 1.f / (0.15f * R), 1.f, 0.f);
        }
        else
            RCache.set_c("sun_far_fade", 0.f, 0.f, 0.f, 0.f);
    }

    if (SE_SUN_NEAR == sub_phase || SE_SUN_MIDDLE == sub_phase)
        RCache.set_ZFunc(D3DCMP_GREATEREQUAL);
    else if (!ps_r2_ls_flags_ext.is(R2FLAGEXT_SUN_ZCULLING))
        RCache.set_ZFunc(D3DCMP_ALWAYS);
    else
        RCache.set_ZFunc(D3DCMP_LESS);

    u32 st_mask = (sub_phase == SE_SUN_FAR) ? 0x00 : 0xFE;
    _D3DSTENCILOP st_pass = (sub_phase == SE_SUN_FAR) ? D3DSTENCILOP_KEEP : D3DSTENCILOP_ZERO;

    RCache.set_Stencil(TRUE, D3DCMP_EQUAL, dwLightMarkerID, 0xff, st_mask,
                       D3DSTENCILOP_KEEP, st_pass, D3DSTENCILOP_KEEP);
    RCache.Render(D3DPT_TRIANGLELIST, Offset, 0, v_count, i_offset, p_count);

    // 3. Dedicated HUD Lighting Phase (SE_SUN_NEAR only)
    if (SE_SUN_NEAR == sub_phase)
    {
        float VertTanHud = -1.0f * tanf(deg2rad((psHUD_FOV * 83.f) / 2.0f));
        float HorzTanHud = -VertTanHud / Device.fASPECT;

        RCache.set_Element(s_accum_direct->E[SE_SUN_NEAR_HUD]);
        RCache.set_CullMode(CULL_NONE);
        
        RCache.set_c("m_shadow", m_shadow_adj);
        RCache.set_c("m_sunmask", m_clouds_shadow);
        RCache.set_c("Ldynamic_dir", L_dir.x, L_dir.y, L_dir.z, 0);
        RCache.set_c("Ldynamic_color", L_clr.x, L_clr.y, L_clr.z, u_diffuse2s(L_clr));
        RCache.set_c("pos_decompression_params_hud", HorzTanHud, VertTanHud, (2.0f * HorzTanHud) / (float)Device.dwWidth, (2.0f * VertTanHud) / (float)Device.dwHeight);
        RCache.set_c("pos_decompression_params2", (float)Device.dwWidth, (float)Device.dwHeight, 1.0f / (float)Device.dwWidth, 1.0f / (float)Device.dwHeight);
        RCache.set_Geometry(g_combine);

        FVF::TL* pv = (FVF::TL*)RCache.Vertex.Lock(4, g_combine->vb_stride, Offset);
        pv->set(-1.f,  1.f, d_Z, 1.f, 0, 0.f, 1.f); pv++;
        pv->set(-1.f, -1.f, d_Z, 0.f, 0, 0.f, 0.f); pv++;
        pv->set( 1.f,  1.f, d_Z, 1.f, 0, 1.f, 1.f); pv++;
        pv->set( 1.f, -1.f, d_Z, 0.f, 0, 1.f, 0.f); pv++;
        RCache.Vertex.Unlock(4, g_combine->vb_stride);

        RCache.set_Stencil(TRUE, D3DCMP_EQUAL, dwLightMarkerID | 0x80, 0xff, 0x00);
        RCache.Render(D3DPT_TRIANGLELIST, Offset, 0, 4, 0, 2);
    }
}

void CRenderTarget::accum_direct_blend()
{
    // blend-copy
    RCache.set_Element(s_accum_direct->E[SE_SUN_LUMINANCE]);
    RCache.set_Geometry(g_combine);

    RCache.set_Stencil(TRUE, D3DCMP_LESSEQUAL, dwLightMarkerID, 0xff, 0x00);
    RCache.set_CullMode(CULL_NONE);
    RCache.set_ColorWriteEnable();

    u32 Offset;
    FVF::TL* pv = (FVF::TL*)RCache.Vertex.Lock(4, g_combine->vb_stride, Offset);
    pv->set(-1.f,  1.f, 0.f, 1.f, 0, 0.f, 1.f); pv++;
    pv->set(-1.f, -1.f, 0.f, 0.f, 0, 0.f, 0.f); pv++;
    pv->set( 1.f,  1.f, 1.f, 1.f, 0, 1.f, 1.f); pv++;
    pv->set( 1.f, -1.f, 1.f, 0.f, 0, 1.f, 0.f); pv++;
    RCache.Vertex.Unlock(4, g_combine->vb_stride);

    RCache.Render(D3DPT_TRIANGLELIST, Offset, 0, 4, 0, 2);
}

void CRenderTarget::accum_direct_finalize()
{
    m_bViewportOverride = false;
    VkCommandBuffer cmd = GetFrameCmd();
    if (m_bRenderingPassActive) { vkCmdEndRendering(cmd); m_bRenderingPassActive = false; }

    if (rt_Accumulator && rt_Accumulator->pRT)
    {
        vk_TransitionImageLayout(
            cmd, rt_Accumulator->pRT->image, VK_IMAGE_ASPECT_COLOR_BIT,
            rt_Accumulator->pRT->currentLayout, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
            VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_2_SHADER_READ_BIT);
        rt_Accumulator->pRT->currentLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    }
    RCache.set_RT(nullptr, 0);
    RCache.set_ZB(nullptr);
}

thread_local bool g_vkRecordingSecondaryGBuffer = false;

// ─── vk_EnsureRenderPassActive ─────────────────────────────────────────────────
// Ensures an active Dynamic Rendering pass before a draw call. X-Ray's UI
// bypasses CRenderTarget::u_setrt, so we must automatically catch it here.
void vk_EnsureRenderPassActive(VkCommandBuffer cmd)
{
    if (g_vkRecordingSecondaryGBuffer) return;

    CRender* render = (CRender*)::Render;
    if (!render || !render->Target)
        return;

    const bool rpDiag = !!strstr(Core.Params, "-vk_rp_diag");

    // Never end an active render pass while an occlusion query is open (VUID-vkCmdEndRendering-None-06999).
    if (render->Target->m_bRenderingPassActive && HW.HasActiveOccq())
        return;

    if (HW.HasPendingTransfers() || RCache.CheckAndResetRenderPassDirty())
    {
        const bool hadPendingXfers = HW.HasPendingTransfers();
        const bool wasSwapchainTgt = !RCache.get_RT(0);

        if (render->Target->m_bRenderingPassActive)
        {
            vkCmdEndRendering(cmd);
            render->Target->m_bRenderingPassActive = false;

            // Dynamic rendering has no subpass-dependency equivalent between
            // separate begin/end scopes in one command buffer. Closing and
            // later reopening the SAME swapchain image mid-frame (the
            // CLEAR -> close -> LOAD reopen pattern) leaves the second
            // scope's writes unsynchronized relative to the first from the
            // validator's point of view — this is what trips
            // SYNC-HAZARD-PRESENT-AFTER-WRITE at present time. Insert an
            // explicit same-layout WAW memory barrier to close the gap.
            if (wasSwapchainTgt)
            {
                vk_TransitionImageLayout(cmd, HW.m_vkSCImages[HW.m_vkCurrentImageIndex], VK_IMAGE_ASPECT_COLOR_BIT,
                    VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                    VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                    VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
            }

            if (rpDiag)
                Msg("~ [RP DIAG] mid-frame CLOSE  f%u img=%u pendingXfers=%d",
                    Device.dwFrame, HW.m_vkCurrentImageIndex, hadPendingXfers ? 1 : 0);
        }
        if (hadPendingXfers)
            HW.FlushDeferredTransfers();
    }

    if (render->Target->m_bRenderingPassActive)
        return;

    VkRenderingAttachmentInfo colorAttachments[4]{};
    uint32_t rtCount = 0;
    VkExtent2D area = HW.m_vkSCExtent;

    // Check all 4 possible RT slots in RCache
    for (int i = 0; i < 4; ++i)
    {
        VkRTVWrapper* rtv = static_cast<VkRTVWrapper*>(RCache.get_RT(i));
        if (!rtv) continue;

        if (i == 0 && rtv->width > 0 && rtv->height > 0)
        {
            area.width = rtv->width;
            area.height = rtv->height;
        }

        colorAttachments[i].sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
        colorAttachments[i].imageView = rtv->view;

        if (rtv->currentLayout == VK_IMAGE_LAYOUT_UNDEFINED)
        {
            colorAttachments[i].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
            if (render->phase == CRender::PHASE_SMAP)
                colorAttachments[i].clearValue.color = {{1.0f, 1.0f, 1.0f, 1.0f}};
            else
                colorAttachments[i].clearValue.color = {{0.0f, 0.0f, 0.0f, 0.0f}};

            vk_TransitionImageLayout(cmd, rtv->image, VK_IMAGE_ASPECT_COLOR_BIT,
                rtv->currentLayout, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);

            rtv->currentLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        }
        else
        {
            colorAttachments[i].loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
        }
        colorAttachments[i].imageLayout = rtv->currentLayout;
        colorAttachments[i].storeOp = VK_ATTACHMENT_STORE_OP_STORE;

        rtCount = i + 1;
    }

    if (rtCount == 0)
    {
        // 1.3 Dynamic Rendering Swapchain Target (UI / Post-process)
        colorAttachments[0].sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
        colorAttachments[0].imageView = HW.m_vkSCImageViews[HW.m_vkCurrentImageIndex];
        colorAttachments[0].imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

        // ─── THE ANTI-ERASURE RENDERING PATCH ───
        if (Device.dwFrame == render->Target->m_lastSwapchainClearFrame)
        {
            // ─── APPEND PASS ───
            colorAttachments[0].loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
        }
        else
        {
            // ─── INITIAL CLEAR PASS ───
            colorAttachments[0].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
            colorAttachments[0].clearValue.color = {{0.25f, 0.0f, 0.25f, 1.0f}}; // Dark Magenta Clear Color (bright magenta hurts my eyes.)
            render->Target->m_lastSwapchainClearFrame = Device.dwFrame;
        }
        colorAttachments[0].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        rtCount = 1;
    }

    VkRenderingAttachmentInfo depthAttachment{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    bool hasDepth = false;

    if (RCache.get_ZB())
    {
        VkDSVWrapper* dsv = static_cast<VkDSVWrapper*>(RCache.get_ZB());
        if (!RCache.get_RT(0) && dsv->width > 0 && dsv->height > 0)
        {
            area.width = dsv->width;
            area.height = dsv->height;
        }

        depthAttachment.imageView = dsv->view;

        if (dsv->currentLayout == VK_IMAGE_LAYOUT_UNDEFINED)
        {
            depthAttachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
            depthAttachment.clearValue.depthStencil = {1.0f, 0};

            const bool fmtHasStencil =
                (dsv->format == VK_FORMAT_D24_UNORM_S8_UINT  ||
                 dsv->format == VK_FORMAT_D32_SFLOAT_S8_UINT ||
                 dsv->format == VK_FORMAT_D16_UNORM_S8_UINT);
            VkImageAspectFlags aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
            if (fmtHasStencil) aspectMask |= VK_IMAGE_ASPECT_STENCIL_BIT;

            vk_TransitionImageLayout(cmd, dsv->image, aspectMask,
                dsv->currentLayout, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
                VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
                VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
                0, VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT);

            dsv->currentLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        }
        else
        {
            depthAttachment.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
        }
        depthAttachment.imageLayout = dsv->currentLayout;
        depthAttachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        hasDepth = true;
    }

    VkRenderingInfo renderInfo{VK_STRUCTURE_TYPE_RENDERING_INFO};
    renderInfo.renderArea.extent = area;
    renderInfo.layerCount = 1;

    if (RCache.get_RT(0) || !hasDepth) // Bind color attachments if RTV exists or it's the swapchain UI pass
    {
        renderInfo.colorAttachmentCount = rtCount;
        renderInfo.pColorAttachments = colorAttachments;
    }
    else
    {
        renderInfo.colorAttachmentCount = 0;
        renderInfo.pColorAttachments = nullptr;
    }

    if (hasDepth)
    {
        VkDSVWrapper* dsv = static_cast<VkDSVWrapper*>(RCache.get_ZB());
        const bool fmtHasStencil =
            (dsv->format == VK_FORMAT_D24_UNORM_S8_UINT  ||
             dsv->format == VK_FORMAT_D32_SFLOAT_S8_UINT ||
             dsv->format == VK_FORMAT_D16_UNORM_S8_UINT);
        renderInfo.pDepthAttachment   = &depthAttachment;
        renderInfo.pStencilAttachment = fmtHasStencil ? &depthAttachment : nullptr;
    }

    vkCmdBeginRendering(cmd, &renderInfo);
    render->Target->m_bRenderingPassActive = true;
    RCache.m_ctx->m_pipelineDirty = true;   // NEW: force full re-eval on the first draw of every new pass instance

    if (rpDiag && !RCache.get_RT(0))
        Msg("~ [RP DIAG] mid-frame REOPEN on SWAPCHAIN f%u img=%u loadOp=%s",
            Device.dwFrame, HW.m_vkCurrentImageIndex,
            (colorAttachments[0].loadOp == VK_ATTACHMENT_LOAD_OP_LOAD) ? "LOAD" : "CLEAR");

    if (render->Target->m_bViewportOverride)
    {
        vkCmdSetViewport(cmd, 0, 1, &render->Target->m_overrideViewport);
        vkCmdSetScissor(cmd, 0, 1, &render->Target->m_overrideScissor);
    }
    else
    {
        VkViewport viewport{};
        viewport.x        = 0.0f;
        viewport.y        = (float)area.height;
        viewport.width    = (float)area.width;
        viewport.height   = -(float)area.height;
        viewport.minDepth = 0.0f;
        viewport.maxDepth = 1.0f;
        vkCmdSetViewport(cmd, 0, 1, &viewport);

        VkRect2D scissor{};
        scissor.offset = {0, 0};
        scissor.extent = area;
        vkCmdSetScissor(cmd, 0, 1, &scissor);
    }

    if (!RCache.get_RT(0))
    {
        // ─── THE ULTIMATE VISIBILITY PATCH ───
        // Force the dynamic state manager to completely disable face culling for the window pass.
        // This guarantees that regardless of vertex winding flips from our negative height,
        // the hardware rasterizer will paint both sides of every single UI quad!
        vkCmdSetCullMode(cmd, VK_CULL_MODE_NONE);
    }
}

// ─────────────────────────────────────────────────────────────────────────────
// phase_gamma_correct — snapshot swapchain → rt_GammaScratch, apply console-only
// hardware-ramp correction (rs_c_gamma/brightness/contrast) via fullscreen quad
// → rt_Generic_0, blit back to swapchain. Mirrors DX11's IDXGIOutput::SetGammaControl
// (Vulkan has no hardware gamma ramp). Menu-driven r__exposure/r__gamma/r__saturation
// are handled natively in combine_2's img_corrections(). Must run AFTER world+UI
// have composited into the swapchain image, and BEFORE PRESENT_SRC_KHR transition.
// ─────────────────────────────────────────────────────────────────────────────
void CRenderTarget::phase_gamma_correct(VkCommandBuffer cmd, VkImage swapchainImage)
{
    // Skip entirely at neutral settings — matches DX11 ramp's identity behavior
    // and avoids the extra blit+draw cost for players who never touch the sliders.
    const float kEps = 0.001f;
    const bool rampNeutral = fabsf(m_fGamma - 1.f) < kEps && fabsf(m_fBrightness - 1.f) < kEps && fabsf(m_fContrast - 1.f) < kEps;
    if (rampNeutral)
        return;

    if (!s_gamma_correct || !rt_GammaScratch || !rt_GammaScratch->pRT) return;

    vk_ScopedPass pass(cmd, "Gamma/Brightness/Contrast Correction", vk_colors::PostProcess);

    // ── 1. Snapshot current swapchain content → rt_GammaScratch ─────────────
    VkImage scratchImage = rt_GammaScratch->pRT->image;

    vk_TransitionImageLayout(cmd, swapchainImage, VK_IMAGE_ASPECT_COLOR_BIT,
        VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
        VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_2_TRANSFER_BIT,
        VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);

    vk_TransitionImageLayout(cmd, scratchImage, VK_IMAGE_ASPECT_COLOR_BIT,
        rt_GammaScratch->pRT->currentLayout, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_2_TRANSFER_BIT,
        VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);

    VkImageCopy region{};
    region.srcSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    region.srcSubresource.layerCount = 1;
    region.dstSubresource = region.srcSubresource;
    region.extent = { dwWidth, dwHeight, 1 };
    vkCmdCopyImage(cmd,
        swapchainImage, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
        scratchImage,   VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        1, &region);

    vk_TransitionImageLayout(cmd, scratchImage, VK_IMAGE_ASPECT_COLOR_BIT,
        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
        VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_ACCESS_2_SHADER_READ_BIT);
    rt_GammaScratch->pRT->currentLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

    vk_TransitionImageLayout(cmd, swapchainImage, VK_IMAGE_ASPECT_COLOR_BIT,
        VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
        VK_ACCESS_2_TRANSFER_READ_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);

    // ── 2. Draw fullscreen quad, sampling rt_GammaScratch, into rt_Generic_0 ─
    if (rt_Generic_0 && rt_Generic_0->pRT) rt_Generic_0->pRT->currentLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    u_setrt(rt_Generic_0, ref_rt(), ref_rt(), &pZB);
    RCache.set_RT(rt_Generic_0 ? rt_Generic_0->pRT : nullptr, 0);
    RCache.set_ZB(&pZB);
    RCache.set_CullMode(CULL_NONE);
    RCache.set_Stencil(FALSE);
    RCache.set_ColorWriteEnable();

    u32 Offset;
    float _w = float(dwWidth);
    float _h = float(dwHeight);
    FVF::TL* pv = (FVF::TL*)RCache.Vertex.Lock(4, g_combine->vb_stride, Offset);
    pv->set(0.f, 0.f,  0.f, 1.f, 0, 0.f, 0.f); pv++; // top-left     -> tc0 (0,0)
    pv->set(0.f, _h,   0.f, 1.f, 0, 0.f, 1.f); pv++; // bottom-left  -> tc0 (0,1)
    pv->set(_w,  0.f,  0.f, 1.f, 0, 1.f, 0.f); pv++; // top-right    -> tc0 (1,0)
    pv->set(_w,  _h,   0.f, 1.f, 0, 1.f, 1.f); pv++; // bottom-right -> tc0 (1,1)
    RCache.Vertex.Unlock(4, g_combine->vb_stride);

    RCache.set_Element(s_gamma_correct->E[0]);
    RCache.set_Geometry(g_combine);
    Fvector4 params;
    params.set(m_fGamma, m_fBrightness, m_fContrast, 0.f);
    RCache.set_c("gamma_correct_params", params);
    RCache.Render(D3DPT_TRIANGLELIST, Offset, 0, 4, 0, 2);

    if (m_bRenderingPassActive)
    {
        vkCmdEndRendering(cmd);
        m_bRenderingPassActive = false;
    }
    RCache.set_RT(nullptr, 0);

    // ── 3. Blit rt_Generic_0 → swapchain (identical idiom to phase_combine) ──
    VkImage srcImage = rt_Generic_0->pRT->image;

    vk_TransitionImageLayout(cmd, srcImage, VK_IMAGE_ASPECT_COLOR_BIT,
        rt_Generic_0->pRT->currentLayout, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
        VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_2_TRANSFER_BIT,
        VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
    rt_Generic_0->pRT->currentLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;

    vk_TransitionImageLayout(cmd, swapchainImage, VK_IMAGE_ASPECT_COLOR_BIT,
        VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_2_TRANSFER_BIT,
        VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);

    VkImageBlit region2{};
    region2.srcSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    region2.srcSubresource.layerCount = 1;
    region2.srcOffsets[1] = { (int32_t)dwWidth, (int32_t)dwHeight, 1 };
    region2.dstSubresource = region2.srcSubresource;
    region2.dstOffsets[1] = { (int32_t)HW.m_vkSCExtent.width, (int32_t)HW.m_vkSCExtent.height, 1 };
    vkCmdBlitImage(cmd,
        srcImage,       VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
        swapchainImage, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        1, &region2, VK_FILTER_LINEAR);

    // Leave swapchain in COLOR_ATTACHMENT_OPTIMAL — End() transitions to PRESENT_SRC_KHR next.
    vk_TransitionImageLayout(cmd, swapchainImage, VK_IMAGE_ASPECT_COLOR_BIT,
        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
        VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
}
