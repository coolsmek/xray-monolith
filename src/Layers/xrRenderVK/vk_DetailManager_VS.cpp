// vk_DetailManager_VS.cpp
// Vulkan port of the DX11 instanced detail (grass) renderer (dx10DetailManager_VS.cpp).
//
// Per-model geometry (hw_Geom/hw_VB/hw_IB) is built by CDetail::Load under USE_VK.
// Instance data (48 B, identical to the DX11 StructuredBuffer layout) is bump-allocated
// from DescriptorManager's per-frame instance ring and bound as a dynamic storage buffer
// (VK_VS_STORAGE_BINDING) read through SV_InstanceID in the vk detail vertex shaders.

#include "stdafx.h"
#include "../xrRender/DetailManager.h"

#include "../../xrEngine/igame_persistent.h"
#include "../../xrEngine/environment.h"

#include "Managers/vk_DescriptorManager.h"

// Vars to store wind prev frame data ( Motion vectors )
static u32 prev_frame = u32(-1);
static float prev_time = 0;
static Fvector4 prev_dir1 = { 0, 0, 0, 0 }, prev_dir2 = { 0, 0, 0, 0 };

const int quant = 16384;

struct InstanceData
{
	Fvector hpb;
	float scale;
	Fvector pos;
	float hemi;
	Fvector4 exdata;
};
static_assert(sizeof(InstanceData) == 48, "VK detail instances must match the shader's StructuredBuffer layout");

static constexpr u32 kMaxInstancesPerDraw = VK_INSTANCE_RING_DRAW_RANGE / sizeof(InstanceData);

void CDetailManager::hw_Load()
{
	hw_Load_Geom();
	hw_Load_Shaders();
}

void CDetailManager::hw_Load_Geom()
{
	// Geometry lives per CDetail (see DetailModel.cpp); nothing shared to build.
	hw_BatchSize = 61;
}

void CDetailManager::hw_Load_Shaders()
{
	// Constants are bound by name in hw_Render_dump; instance storage comes from the
	// per-frame ring, so there is nothing to create up front.
}

void CDetailManager::hw_Unload()
{
}

void CDetailManager::hw_Render(light* L)
{
	PROF_EVENT("CDetailManager::hw_Render", PROF_CAT(Rendering));

	//	Can't use Device.fTimeDelta since it is smoothed! Don't know why, but smoothed value looks more choppy!
	float fDelta = Device.fTimeGlobal - m_global_time_old;
	if ((fDelta < 0) || (fDelta > 1)) fDelta = 0.03;
	m_global_time_old = Device.fTimeGlobal;

	m_time_rot_1 += (PI_MUL_2 * fDelta / swing_current.rot1);
	m_time_rot_2 += (PI_MUL_2 * fDelta / swing_current.rot2);
	m_time_pos += fDelta * swing_current.speed;

	float tm_rot1 = m_time_rot_1;
	float tm_rot2 = m_time_rot_2;

	Fvector4 dir1, dir2;
	dir1.set(_sin(tm_rot1), 0, _cos(tm_rot1), 0).normalize().mul(swing_current.amp1);
	dir2.set(_sin(tm_rot2), 0, _cos(tm_rot2), 0).normalize().mul(swing_current.amp2);

	RCache.set_CullMode(CULL_NONE);
	RCache.set_xform_world(Fidentity);

	float scale = 1.f / float(quant);
	Fvector4 wave, prev_wave;
	Fvector4 consts;

	// Wave0
	consts.set(scale, scale, ps_r__Detail_l_aniso, ps_r__Detail_l_ambient);
	wave.set(1.f / 5.f, 1.f / 7.f, 1.f / 3.f, m_time_pos);
	prev_wave.set(1.f / 5.f, 1.f / 7.f, 1.f / 3.f, prev_time);
	hw_Render_dump(consts, wave.div(PI_MUL_2), dir1, prev_wave.div(PI_MUL_2), prev_dir1, 1, 0, L);

	// Wave1
	wave.set(1.f / 3.f, 1.f / 7.f, 1.f / 5.f, m_time_pos);
	prev_wave.set(1.f / 3.f, 1.f / 7.f, 1.f / 5.f, prev_time);
	hw_Render_dump(consts, wave.div(PI_MUL_2), dir2, prev_wave.div(PI_MUL_2), prev_dir2, 2, 0, L);

	// Still
	consts.set(scale, scale, scale, 1.f);
	hw_Render_dump(consts, wave.div(PI_MUL_2), dir2, prev_wave.div(PI_MUL_2), prev_dir2, 0, 1, L);

	if (prev_frame != Device.dwFrame)
	{
		prev_frame = Device.dwFrame;
		prev_time = m_time_pos;
		prev_dir1.set(dir1);
		prev_dir2.set(dir2);
	}

	RCache.set_CullMode(CULL_CCW);
}

void CDetailManager::hw_Render_dump(const Fvector4& consts, const Fvector4& wave, const Fvector4& wind,
									const Fvector4& prev_wave, const Fvector4& prev_wind, u32 var_id, u32 lod_id, light* L)
{
	if (RImplementation.phase == CRender::PHASE_SMAP && var_id == 0)
		return;

	static shared_str strConsts("consts");
	static shared_str strWave("wave");
	static shared_str strDir2D("dir2D");
	static shared_str strXForm("xform");
	static shared_str strWavePrev("wave_prev");
	static shared_str strDir2DPrev("dir2D_prev");
	static shared_str strPrevPos("benders_prevpos");
	static shared_str strPos("benders_pos");
	static shared_str strGrassSetup("benders_setup");
	static shared_str strGrassAlign("grass_align");

	IGame_Persistent::grass_data& GData = g_pGamePersistent->grass_shader_data;
	Fvector4 player_pos = { 0, 0, 0, 0 };
	int BendersQty = _min(16, ps_ssfx_grass_interactive.y + 1);

	if (ps_ssfx_grass_interactive.x > 0)
		player_pos.set(Device.vCameraPosition.x, Device.vCameraPosition.y, Device.vCameraPosition.z, -1);

	const bool clearVisibilityAfterRender = ps_ssfx_grass_shadows.x <= 0 &&
		(!psDeviceFlags2.test(rsGrassShadow) || RImplementation.phase == CRender::PHASE_NORMAL);

	{
		bool sectorVisible = RImplementation.GMBase.is_sector_visible(RImplementation.pOutdoorSector);

		if (sectorVisible && RImplementation.phase == CRender::PHASE_SMAP && L)
			sectorVisible = L->GMLight.is_sector_visible(RImplementation.pOutdoorSector);

		if (!sectorVisible)
		{
			// Visibility updates append every frame; clear so hidden sectors can't accumulate slots.
			if (clearVisibilityAfterRender)
				for (VisibleSlotList& vis : m_visibles[var_id])
					vis.clear_not_free();
			return;
		}
	}

	// Render state & shaders [only 1st pass]
	RCache.set_Element(objects[0]->shader->E[lod_id], 0);

	RImplementation.apply_lmaterial();

	RCache.set_c(strConsts, consts);
	RCache.set_c(strWave, wave);
	RCache.set_c(strDir2D, wind);
	RCache.set_c(strXForm, Device.mFullTransform);
	RCache.set_c(strGrassAlign, ps_ssfx_terrain_grass_align);
	RCache.set_c(strWavePrev, prev_wave);
	RCache.set_c(strDir2DPrev, prev_wind);

	if (ps_ssfx_grass_interactive.y > 0)
	{
		RCache.set_c(strGrassSetup, ps_ssfx_int_grass_params_1);

		void* GrassData = nullptr;
		RCache.get_ConstantDirect(strPos, BendersQty * sizeof(Fvector4) * 2, &GrassData, 0, 0);
		if (Fvector4* c_grass = (Fvector4*)GrassData)
		{
			c_grass[0].set(player_pos);
			c_grass[16].set(0.0f, -99.0f, 0.0f, 1.0f);

			for (int Bend = 1; Bend < BendersQty; Bend++)
			{
				c_grass[Bend].set(GData.pos[Bend].x, GData.pos[Bend].y, GData.pos[Bend].z, GData.radius_curr[Bend]);
				c_grass[Bend + 16].set(GData.dir[Bend].x, GData.dir[Bend].y, GData.dir[Bend].z, GData.str[Bend]);
			}
		}

		void* prev_GrassData = nullptr;
		RCache.get_ConstantDirect(strPrevPos, BendersQty * sizeof(Fvector4) * 2, &prev_GrassData, 0, 0);
		if (Fvector4* c_prev_grass = (Fvector4*)prev_GrassData)
		{
			for (int Bend = 0; Bend < BendersQty; Bend++)
			{
				c_prev_grass[Bend].set(GData.prev_pos[Bend]);
				c_prev_grass[Bend + 16].set(GData.prev_dir[Bend]);
			}
		}
	}

	vis_list& list = m_visibles[var_id];

	const bool isShadowPass = RImplementation.phase == CRender::PHASE_SMAP;
	const bool bIsSMAP = (isShadowPass && L != nullptr);
	const float cull_sqr_range = bIsSMAP ? _sqr(L->range) : 0.0f;
	const Fvector L_pos = bIsSMAP ? L->position : Fvector().set(0, 0, 0);

	const VkBuffer instanceBuffer = DescriptorManager.GetCurrentInstanceBuffer();
	bool ringExhausted = false;

	for (u32 O = 0; O < objects.size() && !ringExhausted; O++)
	{
		CDetail& Object = *objects[O];
		VisibleSlotList& vis = list[O];
		if (vis.empty())
			continue;

		RCache.set_Geometry(Object.hw_Geom);

		// Candidates not yet visited bound the size of the next ring allocation.
		u32 remaining = vis.total_items();
		InstanceData* c_storage = nullptr;
		u32 chunkOffset = 0;
		u32 chunkCapacity = 0;
		u32 instanceCount = 0;

		auto flush = [&]()
		{
			if (instanceCount == 0)
				return;
			vk_SetVSStorageBuffer(instanceBuffer, chunkOffset);
			RCache.RenderInstancedIndexed(D3DPT_TRIANGLELIST, 0, 0, Object.number_vertices, 0,
				Object.number_indices / 3, instanceCount, 0);
			instanceCount = 0;
			c_storage = nullptr;
		};

		for (const SlotItemVec* items : vis)
		{
			if (ringExhausted)
				break;
			for (SlotItem* pInstance : *items)
			{
				const u32 candidatesLeft = remaining--;
				SlotItem& Instance = *pInstance;

				if (bIsSMAP && L_pos.distance_to_sqr(Instance.pos) >= cull_sqr_range)
					continue;

				float shadow_scale = 1.f;
				if (isShadowPass)
				{
					if (fade_distance <= -1.f)
						shadow_scale -= Instance.pos.distance_to_xz_sqr(light_position) * 0.005f;
					else if (Instance.distance > fade_distance)
						shadow_scale -= (Instance.distance - fade_distance) * 0.005f;

					if (shadow_scale <= 0.f)
						continue;
				}

				if (!c_storage)
				{
					chunkCapacity = _min(candidatesLeft, kMaxInstancesPerDraw);
					c_storage = (InstanceData*)DescriptorManager.AllocateInstanceData(chunkCapacity * sizeof(InstanceData), chunkOffset);
					if (!c_storage)
					{
						ringExhausted = true;
						break;
					}
				}

				InstanceData& D = c_storage[instanceCount++];
				D.hpb = Instance.hpb;
				D.scale = Instance.scale_calculated * shadow_scale;
				D.pos = Instance.pos;
				D.hemi = Instance.c_hemi;
				D.exdata.set(Instance.normal.x, Instance.normal.y, Instance.normal.z, 1);

				if (instanceCount == chunkCapacity)
					flush();
			}
		}

		flush();

		if (clearVisibilityAfterRender)
			vis.clear_not_free();
	}

	// Ring ran dry: still release visibility for the skipped models so slots don't accumulate.
	if (ringExhausted && clearVisibilityAfterRender)
		for (VisibleSlotList& vis : list)
			vis.clear_not_free();

	vk_SetVSStorageBuffer(VK_NULL_HANDLE, 0);
}
