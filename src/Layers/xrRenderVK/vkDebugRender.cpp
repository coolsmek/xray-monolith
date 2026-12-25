#include "stdafx.h"
#include "vkDebugRender.h"
#include "vk_UIShader.h"

void cvkDebugRender::EnsureWireShader()
{
    if (!m_WireShader && !g_dedicated_server)
        m_WireShader.create("editor\\wire");
}

void cvkDebugRender::OnDeviceDestroy()
{
    m_WireShader.destroy();
    for (u32 i = 0; i < dbgShaderCount; ++i)
        m_dbgShaders[i].destroy();
    m_line_vertices.clear();
    m_line_indices.clear();
    m_line_vertices_hud.clear();
    m_line_indices_hud.clear();
}

void cvkDebugRender::Render()
{
    if (m_line_vertices_hud.empty() && m_line_vertices.empty())
        return;

    EnsureWireShader();
    if (!m_WireShader)
    {
        m_line_vertices_hud.clear();
        m_line_indices_hud.clear();
        m_line_vertices.clear();
        m_line_indices.clear();
        return;
    }

    RCache.set_xform_world(Fidentity);
    RCache.set_xform_view(Device.mView);

    if (!m_line_vertices_hud.empty())
    {
        Fmatrix FTold = Device.mFullTransform;
        Device.mFullTransform = Device.mFullTransformHud;
        RCache.set_xform_project(Device.mProjectHud);

        ::Render->rmNear();

        for (auto& m_vert : m_line_vertices_hud)
        {
            const u32& color = m_vert.first;
            xr_vector<FVF::L>& vert_vec = m_vert.second;
            auto& ind_vec = m_line_indices_hud.at(color);
            if (vert_vec.empty() || ind_vec.size() < 2)
                continue;

            RCache.set_Shader(m_WireShader);
            RCache.set_c("tfactor",
                float(color_get_R(color)) / 255.f,
                float(color_get_G(color)) / 255.f,
                float(color_get_B(color)) / 255.f,
                float(color_get_A(color)) / 255.f);
            RCache.dbg_Draw(D3DPT_LINELIST, &vert_vec.front(), (int)vert_vec.size(), &ind_vec.front(), (int)(ind_vec.size() / 2));
        }

        m_line_vertices_hud.clear();
        m_line_indices_hud.clear();

        ::Render->rmNormal();

        Device.mFullTransform = FTold;
        RCache.set_xform_project(Device.mProject);
    }

    if (m_line_vertices.empty())
        return;

    RCache.set_xform_project(Device.mProject);

    for (auto& m_vert : m_line_vertices)
    {
        const u32& color = m_vert.first;
        xr_vector<FVF::L>& vert_vec = m_vert.second;
        auto& ind_vec = m_line_indices.at(color);
        if (vert_vec.empty() || ind_vec.size() < 2)
            continue;

        RCache.set_Shader(m_WireShader);
        RCache.set_c("tfactor",
            float(color_get_R(color)) / 255.f,
            float(color_get_G(color)) / 255.f,
            float(color_get_B(color)) / 255.f,
            float(color_get_A(color)) / 255.f);
        RCache.dbg_Draw(D3DPT_LINELIST, &vert_vec.front(), (int)vert_vec.size(), &ind_vec.front(), (int)(ind_vec.size() / 2));
    }

    m_line_vertices.clear();
    m_line_indices.clear();
}

void cvkDebugRender::add_lines(Fvector const* vertices, u32 const& vertex_count, u16 const* pairs, u32 const& pair_count, u32 const& color, bool bHud)
{
    size_t all_verts_count{}, all_inds_count{};
    for (auto& m_vert : m_line_vertices)
    {
        const u32& col = m_vert.first;
        const xr_vector<FVF::L>& vert_vec = m_vert.second;
        all_verts_count += vert_vec.size();
        all_inds_count += m_line_indices.at(col).size();
    }

    for (auto& m_vert : m_line_vertices_hud)
    {
        const u32& col = m_vert.first;
        const xr_vector<FVF::L>& vert_vec = m_vert.second;
        all_verts_count += vert_vec.size();
        all_inds_count += m_line_indices_hud.at(col).size();
    }

    if (((all_verts_count + vertex_count) >= u16(-1)) || ((all_inds_count + 2 * pair_count) >= u16(-1)))
        Render();

    auto& vert_vec = bHud ? m_line_vertices_hud[color] : m_line_vertices[color];
    auto& ind_vec  = bHud ? m_line_indices_hud[color]  : m_line_indices[color];

    const auto vertices_size = vert_vec.size();
    const auto indices_size  = ind_vec.size();

    ind_vec.resize(indices_size + 2 * pair_count);
    auto I = ind_vec.begin() + indices_size;
    auto E = ind_vec.end();
    const u16* J = pairs;
    for (; I != E; ++I, ++J)
        *I = (u16)(vertices_size + *J);

    vert_vec.resize(vertices_size + vertex_count);
    auto i = vert_vec.begin() + vertices_size;
    auto e = vert_vec.end();
    Fvector const* j = vertices;
    for (; i != e; ++i, ++j)
    {
        i->color = color;
        i->p = *j;
    }
}

void cvkDebugRender::NextSceneMode()
{
    // Not supported in DX10/11/VK
}

void cvkDebugRender::ZEnable(bool bEnable)
{
    RCache.set_Z(bEnable);
}

void cvkDebugRender::OnFrameEnd()
{
    RCache.OnFrameEnd();
}

void cvkDebugRender::SetShader(const debug_shader& shader)
{
    RCache.set_Shader(static_cast<vkUIShader*>(&*shader)->hShader);
}

void cvkDebugRender::CacheSetXformWorld(const Fmatrix& M)
{
    RCache.set_xform_world(M);
}

void cvkDebugRender::CacheSetCullMode(CullMode m)
{
    RCache.set_CullMode(CULL_NONE + m);
}

void cvkDebugRender::SetAmbient(u32 /*colour*/)
{
    // Not used in DX10/11/VK
}

void cvkDebugRender::SetDebugShader(dbgShaderHandle shdHandle)
{
    R_ASSERT(shdHandle < dbgShaderCount);

    static const LPCSTR dbgShaderParams[][2] =
    {
        { "hud\\default", "ui\\ui_pop_up_active_back" },
    };

    if (!m_dbgShaders[shdHandle])
        m_dbgShaders[shdHandle].create(dbgShaderParams[shdHandle][0], dbgShaderParams[shdHandle][1]);

    RCache.set_Shader(m_dbgShaders[shdHandle]);
}

void cvkDebugRender::DestroyDebugShader(dbgShaderHandle shdHandle)
{
    R_ASSERT(shdHandle < dbgShaderCount);
    m_dbgShaders[shdHandle].destroy();
}

void cvkDebugRender::dbg_DrawTRI(Fmatrix& T, Fvector& p1, Fvector& p2, Fvector& p3, u32 C)
{
    RCache.dbg_DrawTRI(T, p1, p2, p3, C);
}
