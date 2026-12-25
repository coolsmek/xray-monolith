// Stateful abstraction and Draw Dispatcher
/*vk_Backend.cpp: Implements the Vulkan-specific non-inline members of the shared CBackend class.
The inline drawing logic has been moved to vkR_Backend_Runtime.h to integrate with X-Ray's execution flow. */

#include "stdafx.h"

// Note: No local CBackend vk_Backend instantiation here anymore.
// The engine instantiates 'CBackend RCache;' globally in R_Backend.cpp.
#include "../Managers/vk_PipelineCache.h"

thread_local VkRecordContext* CBackend::m_ctx = &g_vkPrimaryContext;

void CBackend::SetActiveCommandBuffer(VkCommandBuffer cmd)
{
    m_ctx->m_activeCmdBuffer = cmd;
    m_ctx->m_cmdBoundVB       = VK_NULL_HANDLE;
    m_ctx->m_cmdBoundVBStride = 0;
    //comment out ResetDynamicStateCache to validate increment 3 of MT G-Buffer rendering 
    // -> triggers the expected geometry corruption symptom
    PipelineCache.ResetDynamicStateCache(m_ctx);
}

void CBackend::OnFrameBegin(VkCommandBuffer cmdBuffer, u32 imageIndex)
{
    SetActiveCommandBuffer(cmdBuffer);
    m_ctx->m_currentImageIndex = imageIndex;

    // Set default front face matching X-Ray's CW expectations under inverted viewport Y
    if (m_ctx->m_activeCmdBuffer)
    {
        g_vkCmdSetFrontFace(m_ctx->m_activeCmdBuffer, VK_FRONT_FACE_CLOCKWISE);
    }

    // Per-frame sub-range isolation (Option A):
    if (cmdBuffer != VK_NULL_HANDLE)
    {
        const u32 frameSlot     = HW.m_vkCurrentFrame % CHW::MAX_FRAMES_IN_FLIGHT;
        const u32 framesInFlight = CHW::MAX_FRAMES_IN_FLIGHT;
        Vertex.FrameReset(frameSlot, framesInFlight);
        Index.FrameReset(frameSlot, framesInFlight);
    }

    // Zero per-frame render stats
    if (cmdBuffer != VK_NULL_HANDLE)
        Memory.mem_fill(&stat, 0, sizeof(stat));

    // Clear standard stream registers safely on initialization
    Memory.mem_fill(m_ctx->m_boundVertexStreams, 0, sizeof(m_ctx->m_boundVertexStreams));

    m_ctx->m_boundIndexStream = VK_NULL_HANDLE;
    m_ctx->m_boundIndexOffset = 0;
    m_ctx->m_boundIndexType   = VK_INDEX_TYPE_UINT16;

    // Reset CPU-side pointer caches
    Invalidate();
    InvalidateCtx();
}

void CBackend::InvalidateCtx()
{
    auto* c = m_ctx;
    c->pRT[0] = c->pRT[1] = c->pRT[2] = c->pRT[3] = nullptr;
    c->pZB = nullptr;

    c->decl = nullptr; c->vb = nullptr; c->ib = nullptr; c->vb_stride = 0;
    c->m_cmdBoundVB = VK_NULL_HANDLE; c->m_cmdBoundVBStride = 0;
    c->state = nullptr; c->ps = nullptr; c->vs = nullptr; c->gs = nullptr; c->cs = nullptr;
    c->ctable = nullptr;

    c->stencil_enable = c->stencil_func = c->stencil_ref = c->stencil_mask = u32(-1);
    c->stencil_writemask = c->stencil_fail = c->stencil_pass = c->stencil_zfail = u32(-1);
    c->fill_mode = c->cull_mode = c->z_enable = c->z_write_enable = c->z_func = u32(-1);
    c->alpha_ref = c->colorwrite_mask = u32(-1);
    c->blend_enable = c->blend_src = c->blend_dst = c->blend_op = u32(-1);
    c->blend_src_alpha = c->blend_dst_alpha = c->blend_op_alpha = u32(-1);

    c->m_texturesDirty = true;
    c->m_pipelineDirty = true;

    // set_Textures() early-returns when T is unchanged, so T must be cleared alongside the texture slots.
    c->T = nullptr;
    for (int i = 0; i < mtMaxPixelShaderTextures; ++i) c->textures_ps[i] = nullptr;
    for (int i = 0; i < mtMaxVertexShaderTextures; ++i) c->textures_vs[i] = nullptr;
    for (int i = 0; i < mtMaxGeometryShaderTextures; ++i) c->textures_gs[i] = nullptr;
    for (int i = 0; i < mtMaxComputeShaderTextures; ++i) c->textures_cs[i] = nullptr;
    for (int i = 0; i < mtMaxHullShaderTextures; ++i) c->textures_hs[i] = nullptr;
    for (int i = 0; i < mtMaxDomainShaderTextures; ++i) c->textures_ds[i] = nullptr;

    c->xforms.unmap();
    c->hemi.unmap();
    c->tree.unmap();

    c->s_lastBoundSet = VK_NULL_HANDLE;
    c->s_lastDynOffsets.clear();

    // Also drop cached pipeline + dynamic state (vkCmdSet*) so callers after
    // vkCmdExecuteCommands re-emit every dynamic state on the next draw.
    PipelineCache.ResetDynamicStateCache(c);
}

void CBackend::SetVertexStream(u32 streamSlot, VkBufferWrapper* buf, VkDeviceSize offset, u32 stride)
{
    if (streamSlot >= 4) return;
    if (!buf) return;
    m_ctx->m_boundVertexStreams[streamSlot].VBuffer = buf->buffer;
    m_ctx->m_boundVertexStreams[streamSlot].Offset  = offset;
    m_ctx->m_boundVertexStreams[streamSlot].Stride  = stride;

    if (buf->buffer && m_ctx->m_activeCmdBuffer)
    {
        VkDeviceSize vkSize = (buf->size > offset) ? (buf->size - offset) : buf->size;
        VkDeviceSize vkStride = stride;
        g_vkCmdBindVertexBuffers2(m_ctx->m_activeCmdBuffer, streamSlot, 1, &buf->buffer, &offset, &vkSize, &vkStride);
        if (streamSlot == 0)
        {
            m_ctx->m_cmdBoundVB       = buf->buffer;
            m_ctx->m_cmdBoundVBStride = stride;
        }
    }
}

void CBackend::SetIndexStream(VkBuffer buffer, VkDeviceSize offset, VkIndexType indexType)
{
    m_ctx->m_boundIndexStream = buffer;
    m_ctx->m_boundIndexOffset = offset;
    m_ctx->m_boundIndexType   = indexType;
}

ID3DState* ID3DState::Create(const SimulatorStates& state_code)
{
    ID3DState* out = xr_new<ID3DState>();
    const auto& states = state_code.GetStates();

    // DX10/11 pass states are complete blend-state objects: an unspecified
    // RenderTargetWriteMask means "write all channels". Mirror that so a
    // preceding mask pass's colorwrite=0 never leaks into later passes.
    out->colorwrite_mask = 0xF;
    out->flags |= F_COLORWRITE;

    for (const auto& S : states)
    {
        if (S.type == 2) // SamplerState: v1 = stage, v2 = D3DSAMP_*, v3 = value
        {
            if (S.v1 < 16 && (S.v2 == D3DSAMP_ADDRESSU || S.v2 == D3DSAMP_ADDRESSV))
            {
                if (S.v3 == D3DTADDRESS_CLAMP)
                    out->sampler_clamp_mask |= (1u << S.v1);
                else
                    out->sampler_clamp_mask &= ~(1u << S.v1);
            }
            continue;
        }
        if (S.type != 0) continue; // RenderState only
        switch (S.v1)
        {
        case D3DRS_ZENABLE:
            out->z_enable = S.v2 ? TRUE : FALSE;
            out->flags |= F_ZENABLE;
            break;
        case D3DRS_ZWRITEENABLE:
            out->z_write_enable = S.v2 ? TRUE : FALSE;
            out->flags |= F_ZWRITE;
            break;
        case D3DRS_ZFUNC:
            out->z_func = S.v2;
            out->flags |= F_ZFUNC;
            break;
        case D3DRS_COLORWRITEENABLE:
            out->colorwrite_mask = S.v2;
            out->flags |= F_COLORWRITE;
            break;
        case D3DRS_ALPHATESTENABLE:
            if (!S.v2)
            {
                out->alpha_ref = 0;
                out->flags |= F_ALPHAREF;
            }
            break;
        case D3DRS_ALPHAREF:
            out->alpha_ref = S.v2;
            out->flags |= F_ALPHAREF;
            break;
        case D3DRS_CULLMODE:
            out->cull_mode = S.v2;
            out->flags |= F_CULLMODE;
            break;
        case D3DRS_STENCILENABLE:
            out->stencil_enable = S.v2 ? TRUE : FALSE;
            out->flags |= F_STENCIL | F_STENCIL_EN;
            break;
        case D3DRS_STENCILFUNC:
            out->stencil_func = S.v2;
            out->flags |= F_STENCIL | F_STENCIL_FUNC;
            break;
        case D3DRS_STENCILREF:
            out->stencil_ref = S.v2;
            out->flags |= F_STENCIL | F_STENCIL_REF;
            break;
        case D3DRS_STENCILMASK:
            out->stencil_mask = S.v2;
            out->flags |= F_STENCIL | F_STENCIL_MASK;
            break;
        case D3DRS_STENCILWRITEMASK:
            out->stencil_writemask = S.v2;
            out->flags |= F_STENCIL | F_STENCIL_WM;
            break;
        case D3DRS_STENCILFAIL:
            out->stencil_fail = S.v2;
            out->flags |= F_STENCIL | F_STENCIL_FAIL;
            break;
        case D3DRS_STENCILPASS:
            out->stencil_pass = S.v2;
            out->flags |= F_STENCIL | F_STENCIL_PASS;
            break;
        case D3DRS_STENCILZFAIL:
            out->stencil_zfail = S.v2;
            out->flags |= F_STENCIL | F_STENCIL_ZFAIL;
            break;
        case D3DRS_ALPHABLENDENABLE:
            out->blend_enable = S.v2 ? TRUE : FALSE;
            out->flags |= F_BLEND;
            break;
        case D3DRS_SRCBLEND:
            out->blend_src = S.v2;
            out->flags |= F_BLEND;
            break;
        case D3DRS_DESTBLEND:
            out->blend_dst = S.v2;
            out->flags |= F_BLEND;
            break;
        case D3DRS_BLENDOP:
            out->blend_op = S.v2;
            out->flags |= F_BLEND;
            break;
        case 207: // D3DRS_SRCBLENDALPHA
            out->blend_src_alpha = S.v2;
            out->flags |= F_BLEND;
            break;
        case 208: // D3DRS_DESTBLENDALPHA
            out->blend_dst_alpha = S.v2;
            out->flags |= F_BLEND;
            break;
        case 209: // D3DRS_BLENDOPALPHA
            out->blend_op_alpha = S.v2;
            out->flags |= F_BLEND;
            break;
        }
    }

    return out;
}

unsigned long ID3DState::Release()
{
    ID3DState* self = this;
    xr_delete(self);
    return 0;
}

void CBackend::set_States(ID3DState* _state)
{
    if (!_state) return;

    const u32 f = _state->flags;

    if (f & ID3DState::F_ZENABLE)    set_Z(_state->z_enable);
    if (f & ID3DState::F_ZWRITE)     set_ZWrite(_state->z_write_enable);
    if (f & ID3DState::F_ZFUNC)      set_ZFunc(_state->z_func);
    if (f & ID3DState::F_COLORWRITE) set_ColorWriteEnable(_state->colorwrite_mask);
    if (f & ID3DState::F_ALPHAREF)   set_AlphaRef(_state->alpha_ref);
    if (f & ID3DState::F_CULLMODE)   set_CullMode(_state->cull_mode);

    if (f & ID3DState::F_STENCIL)
    {
        set_Stencil(
            (f & ID3DState::F_STENCIL_EN)    ? _state->stencil_enable    : m_ctx->stencil_enable,
            (f & ID3DState::F_STENCIL_FUNC)  ? _state->stencil_func      : m_ctx->stencil_func,
            (f & ID3DState::F_STENCIL_REF)   ? _state->stencil_ref       : m_ctx->stencil_ref,
            (f & ID3DState::F_STENCIL_MASK)  ? _state->stencil_mask      : m_ctx->stencil_mask,
            (f & ID3DState::F_STENCIL_WM)    ? _state->stencil_writemask : m_ctx->stencil_writemask,
            (f & ID3DState::F_STENCIL_FAIL)  ? _state->stencil_fail      : m_ctx->stencil_fail,
            (f & ID3DState::F_STENCIL_PASS)  ? _state->stencil_pass      : m_ctx->stencil_pass,
            (f & ID3DState::F_STENCIL_ZFAIL) ? _state->stencil_zfail     : m_ctx->stencil_zfail
        );
    }

    if (f & ID3DState::F_BLEND)
    {
        m_ctx->blend_enable    = _state->blend_enable;
        m_ctx->blend_src       = _state->blend_src;
        m_ctx->blend_dst       = _state->blend_dst;
        m_ctx->blend_op        = _state->blend_op;
        m_ctx->blend_src_alpha = _state->blend_src_alpha;
        m_ctx->blend_dst_alpha = _state->blend_dst_alpha;
        m_ctx->blend_op_alpha  = _state->blend_op_alpha;
    }

    if (m_ctx->state != _state)
    {
        PGO(Msg("PGO:state_block"));
#ifdef DEBUG
        stat.states++;
#endif
#if defined(USE_VK)
        const u32 oldClamp = m_ctx->state ? m_ctx->state->sampler_clamp_mask : 0u;
        if (oldClamp != _state->sampler_clamp_mask)
            m_ctx->m_texturesDirty = true;
#endif
        m_ctx->state = _state;
    }

#if defined(USE_VK)
    m_ctx->m_pipelineDirty = true;
#endif
}

void CBackend::set_States(ref_state& _state)
{
    if (_state)
        set_States(_state->state);
}

void CBackend::set_Blend(u32 enable, u32 src, u32 dst, u32 op,
                         u32 srcA, u32 dstA, u32 opA)
{
    m_ctx->blend_enable    = enable ? TRUE : FALSE;
    m_ctx->blend_src       = src;
    m_ctx->blend_dst       = dst;
    m_ctx->blend_op        = op;
    m_ctx->blend_src_alpha = srcA;
    m_ctx->blend_dst_alpha = dstA;
    m_ctx->blend_op_alpha  = opA;
#if defined(USE_VK)
    m_ctx->m_pipelineDirty = true;
#endif
}
