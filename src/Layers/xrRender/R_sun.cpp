#include "stdafx.h"
#include "../../xrEngine/igame_persistent.h"
#include "../../xrEngine/irenderable.h"
#include "FBasicVisual.h"

#include "R_sun_support.h"

// In VK builds, D3DX9 is not included — define D3DXMATRIX as a local alias
// so the matrix cast expressions below compile (memory layouts are identical).
#ifdef USE_VK
// rVK.cpp — Increment 14 Pass 4 MT shadow recording + -vk_render_perf split timers
u32  vk_ShadowMTWorkerCount(CDSGraphManager& g, u32 cascade);
void vk_RenderShadowCascadeMT(CDSGraphManager& g, u32 cascade, u32 workerCount);
extern float g_vkShadowTravMs;
extern float g_vkShadowRecMs;
extern float g_vkShadowMtMs;
extern float g_vkShadowGrassMs;
extern float g_vkShadowTshMs;
extern float g_vkShadowCacheMs;
struct vk_ShPerfScope
{
	float& acc; bool on; CTimer t;
	vk_ShPerfScope(float& a, bool o) : acc(a), on(o) { if (on) t.Start(); }
	~vk_ShPerfScope() { if (on) acc += t.GetElapsed_sec() * 1000.f; }
};
#define VK_SH_PERF(acc) vk_ShPerfScope vkShPerfScope(acc, s_vkRenderPerf)
typedef Fmatrix D3DXMATRIX;
inline Fmatrix* D3DXMatrixInverse(Fmatrix* out, float* pDeterminant, const Fmatrix* in) {
    if (!out || !in) return out;
    const float* m = &in->m[0][0];
    float inv[16];

    inv[0]  =  m[5]  * m[10] * m[15] - m[5]  * m[11] * m[14] - m[9]  * m[6]  * m[15] + m[9]  * m[7]  * m[14] + m[13] * m[6]  * m[11] - m[13] * m[7]  * m[10];
    inv[4]  = -m[4]  * m[10] * m[15] + m[4]  * m[11] * m[14] + m[8]  * m[6]  * m[15] - m[8]  * m[7]  * m[14] - m[12] * m[6]  * m[11] + m[12] * m[7]  * m[10];
    inv[8]  =  m[4]  * m[9]  * m[15] - m[4]  * m[11] * m[13] - m[8]  * m[5]  * m[15] + m[8]  * m[7]  * m[13] + m[12] * m[5]  * m[11] - m[12] * m[7]  * m[9];
    inv[12] = -m[4]  * m[9]  * m[14] + m[4]  * m[10] * m[13] + m[8]  * m[5]  * m[14] - m[8]  * m[6]  * m[13] - m[12] * m[5]  * m[10] + m[12] * m[6]  * m[9];
    inv[1]  = -m[1]  * m[10] * m[15] + m[1]  * m[11] * m[14] + m[9]  * m[2]  * m[15] - m[9]  * m[3]  * m[14] - m[13] * m[2]  * m[11] + m[13] * m[3]  * m[10];
    inv[5]  =  m[0]  * m[10] * m[15] - m[0]  * m[11] * m[14] - m[8]  * m[2]  * m[15] + m[8]  * m[3]  * m[14] + m[12] * m[2]  * m[11] - m[12] * m[3]  * m[10];
    inv[9]  = -m[0]  * m[9]  * m[15] + m[0]  * m[11] * m[13] + m[8]  * m[1]  * m[15] - m[8]  * m[3]  * m[13] - m[12] * m[1]  * m[11] + m[12] * m[3]  * m[9];
    inv[13] =  m[0]  * m[9]  * m[14] - m[0]  * m[10] * m[13] - m[8]  * m[1]  * m[14] + m[8]  * m[2]  * m[13] + m[12] * m[1]  * m[10] - m[12] * m[2]  * m[9];
    inv[2]  =  m[1]  * m[6]  * m[15] - m[1]  * m[7]  * m[14] - m[5]  * m[2]  * m[15] + m[5]  * m[3]  * m[14] + m[13] * m[2]  * m[7]  - m[13] * m[3]  * m[6];
    inv[6]  = -m[0]  * m[6]  * m[15] + m[0]  * m[7]  * m[14] + m[4]  * m[2]  * m[15] - m[4]  * m[3]  * m[14] - m[12] * m[2]  * m[7]  + m[12] * m[3]  * m[6];
    inv[10] =  m[0]  * m[5]  * m[15] - m[0]  * m[7]  * m[13] - m[4]  * m[1]  * m[15] + m[4]  * m[3]  * m[13] + m[12] * m[1]  * m[7]  - m[12] * m[3]  * m[5];
    inv[14] = -m[0]  * m[5]  * m[14] + m[0]  * m[6]  * m[13] + m[4]  * m[1]  * m[14] - m[4]  * m[2]  * m[13] - m[12] * m[1]  * m[6]  + m[12] * m[2]  * m[5];
    inv[3]  = -m[1]  * m[6]  * m[11] + m[1]  * m[7]  * m[10] + m[5]  * m[2]  * m[11] - m[5]  * m[3]  * m[10] - m[9]  * m[2]  * m[7]  + m[9]  * m[3]  * m[6];
    inv[7]  =  m[0]  * m[6]  * m[11] - m[0]  * m[7]  * m[10] - m[4]  * m[2]  * m[11] + m[4]  * m[3]  * m[10] + m[8]  * m[2]  * m[7]  - m[8]  * m[3]  * m[6];
    inv[11] = -m[0]  * m[5]  * m[11] + m[0]  * m[7]  * m[9]  + m[4]  * m[1]  * m[11] - m[4]  * m[3]  * m[9]  - m[8]  * m[1]  * m[7]  + m[8]  * m[3]  * m[5];
    inv[15] =  m[0]  * m[5]  * m[10] - m[0]  * m[6]  * m[9]  - m[4]  * m[1]  * m[10] + m[4]  * m[2]  * m[9]  + m[8]  * m[1]  * m[6]  - m[8]  * m[2]  * m[5];

    float det = m[0] * inv[0] + m[1] * inv[4] + m[2] * inv[8] + m[3] * inv[12];
    if (pDeterminant) *pDeterminant = det;
    if (_abs(det) <= flt_zero) return nullptr;

    float invDet = 1.0f / det;
    float* dst = &out->m[0][0];
    for (int i = 0; i < 16; ++i)
        dst[i] = inv[i] * invDet;

    return out;
}
inline Fmatrix* D3DXMatrixOrthoOffCenterLH(Fmatrix* out,
    float l, float r, float b, float t, float zn, float zf) {
    if (out) out->build_projection_ortho(r - l, t - b, zn, zf); return out;
}
#else
#define VK_SH_PERF(acc)
#endif // USE_VK

constexpr float tweak_COP_initial_offs = 1200.f;

float OLES_SUN_LIMIT_27_01_07 = 100.f;

//////////////////////////////////////////////////////////////////////////
// tables to calculate view-frustum bounds in world space
// note: D3D uses [0..1] range for Z
static Fvector3 corners[8] = {
	{-1, -1, 0}, {-1, -1, +1},
	{-1, +1, +1}, {-1, +1, 0},
	{+1, +1, +1}, {+1, +1, 0},
	{+1, -1, +1}, {+1, -1, 0}
};
static int facetable[6][4] = {
	{6, 7, 5, 4}, {1, 0, 7, 6},
	{1, 2, 3, 0}, {3, 2, 4, 5},
	// near and far planes
	{0, 3, 5, 7}, {1, 6, 4, 2},
};

//////////////////////////////////////////////////////////////////////////
Fvector3 wform(Fmatrix& m, Fvector3 const& v)
{
	Fvector4 r;
	r.x = v.x * m._11 + v.y * m._21 + v.z * m._31 + m._41;
	r.y = v.x * m._12 + v.y * m._22 + v.z * m._32 + m._42;
	r.z = v.x * m._13 + v.y * m._23 + v.z * m._33 + m._43;
	r.w = v.x * m._14 + v.y * m._24 + v.z * m._34 + m._44;
	// VERIFY		(r.w>0.f);
	float invW = 1.0f / r.w;
	Fvector3 r3 = { r.x * invW, r.y * invW, r.z * invW };
	return r3;
}

#ifdef USE_VK
// Increment 17E: caster-culling planes for a stable cascade. Takes the view pyramid (apex at the camera,
// far base at view depth `depth`) and extrudes it toward the sun (-L_dir) to infinity. Only casters inside
// this volume can shadow a visible receiver within `depth`. Returns the number of outward-positive planes
// written. Leaving out any plane is conservative, so degenerate cases simply produce fewer planes.
static u32 vk_build_sun_swept_view_planes(const Fmatrix& view_proj_inv, const Fvector& cam_pos, const Fvector& cam_dir,
                                          const Fvector& L_dir, float depth, Fplane* out, u32 max_out)
{
	static const float ndc_xy[4][2] = { {-1, -1}, {-1, +1}, {+1, +1}, {+1, -1} };

	Fvector pts[5];
	pts[0] = cam_pos;
	for (int i = 0; i < 4; i++)
	{
		Fmatrix inv = view_proj_inv;
		Fvector ray = wform(inv, Fvector().set(ndc_xy[i][0], ndc_xy[i][1], 0.f));
		ray.sub(cam_pos);
		float fwd = ray.dotproduct(cam_dir);
		if (fwd < 1e-6f)
		{
			ray = wform(inv, Fvector().set(ndc_xy[i][0], ndc_xy[i][1], 1.f));
			ray.sub(cam_pos);
			fwd = ray.dotproduct(cam_dir);
			if (fwd < 1e-6f || !_finite(fwd))
				return 0;
		}
		pts[1 + i].mad(cam_pos, ray, depth / fwd);
	}

	// 4 side triangles + far base quad
	static const int faces[5][4] = { {0, 1, 2, -1}, {0, 2, 3, -1}, {0, 3, 4, -1}, {0, 4, 1, -1}, {1, 2, 3, 4} };
	static const int face_n[5] = { 3, 3, 3, 3, 4 };

	Fvector cog = { 0, 0, 0 };
	for (const Fvector& p : pts) cog.add(p);
	cog.div(5.f);

	Fplane fpl[5];
	bool kept[5];
	for (int f = 0; f < 5; f++)
	{
		const Fvector& p0 = pts[faces[f][0]];
		Fvector e1, e2, n;
		e1.sub(pts[faces[f][1]], p0);
		e2.sub(pts[faces[f][2]], p0);
		n.crossproduct(e1, e2);
		const float len = n.magnitude();
		if (len < 1e-6f || !_finite(len))
			return 0;
		n.div(len);
		if (n.dotproduct(Fvector().sub(cog, p0)) > 0.f) n.invert();
		fpl[f].n = n;
		fpl[f].d = -n.dotproduct(p0);
		// Faces looking away from the sun stay as boundaries of the swept volume
		kept[f] = n.dotproduct(L_dir) >= 0.f;
	}

	u32 count = 0;
	for (int f = 0; f < 5 && count < max_out; f++)
		if (kept[f]) out[count++] = fpl[f];

	// Silhouette edges (between a kept and a swept face) extruded along the light direction
	for (int f = 0; f < 5; f++)
	{
		if (!kept[f]) continue;
		for (int e = 0; e < face_n[f]; e++)
		{
			const int a = faces[f][e], b = faces[f][(e + 1) % face_n[f]];
			for (int g = 0; g < 5; g++)
			{
				if (g == f || kept[g]) continue;
				bool shared = false;
				for (int k = 0; k < face_n[g] && !shared; k++)
				{
					const int c = faces[g][k], d = faces[g][(k + 1) % face_n[g]];
					shared = (c == a && d == b) || (c == b && d == a);
				}
				if (!shared) continue;

				Fvector edge, n;
				edge.sub(pts[b], pts[a]);
				n.crossproduct(edge, L_dir);
				const float len = n.magnitude();
				if (len > 1e-6f && _finite(len) && count < max_out)
				{
					n.div(len);
					if (n.dotproduct(Fvector().sub(cog, pts[a])) > 0.f) n.invert();
					out[count].n = n;
					out[count].d = -n.dotproduct(pts[a]);
					count++;
				}
				break;
			}
		}
	}
	return count;
}
#endif // USE_VK

void CRender::init_cacades()
{
#ifdef USE_VK
	const bool use_4th = (ps_r2_sun_cascade_ext != 0);
#else
	const bool use_4th = false;
#endif
	u32 cascade_count = use_4th ? 4 : 3;
	m_sun_cascades.resize(cascade_count);

	float fBias = -0.0000025f;
	//	float size = MAP_SIZE_START;
	m_sun_cascades[0].reset_chain = true;
	m_sun_cascades[0].size = ps_ssfx_shadow_cascades.x; //20
	m_sun_cascades[0].bias = m_sun_cascades[0].size * fBias;

	m_sun_cascades[1].reset_chain = false;
	m_sun_cascades[1].size = ps_ssfx_shadow_cascades.y; //40
	m_sun_cascades[1].bias = m_sun_cascades[1].size * fBias;

	m_sun_cascades[2].reset_chain = false;
	m_sun_cascades[2].size = ps_ssfx_shadow_cascades.z; //160
	m_sun_cascades[2].bias = m_sun_cascades[2].size * fBias;

#ifdef USE_VK
	if (use_4th)
	{
		m_sun_cascades[3].reset_chain = false;
		m_sun_cascades[3].size = ps_r2_sun_cascade_far_size; //600
		m_sun_cascades[3].bias = m_sun_cascades[3].size * fBias;
	}
#endif

	// 	for( u32 i = 0; i < cascade_count; ++i )
	// 	{
	// 		m_sun_cascades[i].size = size;
	// 		size *= MAP_GROW_FACTOR;
	// 	}
	/// 	m_sun_cascades[m_sun_cascades.size()-1].size = 80;
}

void CRender::render_sun_cascades()
{
	bool b_need_to_render_sunshafts = Target->need_to_render_sunshafts();
	bool last_cascade_chain_mode = m_sun_cascades.back().reset_chain;
	if (b_need_to_render_sunshafts)
		m_sun_cascades[m_sun_cascades.size() - 1].reset_chain = true;

	for (u32 i = 0; i < m_sun_cascades.size(); ++i)
		render_sun_cascade(i);

	if (b_need_to_render_sunshafts)
		m_sun_cascades[m_sun_cascades.size() - 1].reset_chain = last_cascade_chain_mode;
}

void CRender::render_sun_cascade(u32 cascade_ind)
{
	PROF_EVENT("Render Cascade", PROF_CAT(Rendering));
	light* fuckingsun = (light*)Lights.sun_adapted._get();
	sun::cascade& cascade = m_sun_cascades[cascade_ind];

	CFrustum& cull_frustum = cascade.cull_frustum;
	xr_vector<Fplane> cull_planes;
	Fvector3& cull_COP = cascade.cull_COP;
	Fmatrix& cull_xform = cascade.cull_xform;
	float effective_bias = cascade.bias;

#ifdef USE_VK
	// Stable mode: 1 = all cascades camera-centred & texel-snapped, 2 = far cascade only
	const bool stable_cascade = (ps_r2_sun_cascade_stable == 1) ||
		(ps_r2_sun_cascade_stable == 2 && cascade_ind == m_sun_cascades.size() - 1);
	// Increment 17F: cached static shadow map on eligible stable cascades
	const bool cache_eligible = stable_cascade && ps_r2_sun_cascade_cache &&
		(cascade_ind < CHW::VK_SMAP_MAX_CASCADES) &&
		(ps_r2_sun_cascade_cache_from < 0
			? (cascade_ind == m_sun_cascades.size() - 1)
			: (cascade_ind >= u32(ps_r2_sun_cascade_cache_from)));
	const float cache_margin = cache_eligible ? _max(12.f, cascade.size * 0.05f) : 0.f;
	bool use_cached_static = false;
	bool rebuild_static_cache = false;
	CFrustum static_cull_frustum;
	Fvector cached_build_L_dir = { 0.f, -1.f, 0.f };
	float cached_build_z_far = 0.f;
	float cached_build_dist = 0.f;

	if (cache_eligible)
	{
		auto& sc = Target->m_sunStaticCache[cascade_ind];
		Fvector L_dir_cur;
		L_dir_cur.set(fuckingsun->direction).normalize();
		const bool level_ok = (sc.outdoor_sector == (const void*)pOutdoorSector);
		const bool size_ok  = (_abs(sc.size - cascade.size) < 0.01f);
		const bool pos_ok   = (Device.vCameraPosition.distance_to_sqr(sc.cam_pos) <= cache_margin * cache_margin);
		// ~0.15 deg sun rotation threshold (cos(0.15 deg) ~= 0.99999657)
		const bool dir_ok   = (L_dir_cur.dotproduct(sc.L_dir) >= 0.9999965f);
		const bool rt_ok    = (Target->rt_smap_static_cache[cascade_ind] != nullptr);

		if (sc.valid && rt_ok && level_ok && size_ok && pos_ok && dir_ok)
		{
			use_cached_static = true;
		}
		else
		{
			// Stagger: if another cascade already rebuilt its cache this frame and this one still has a
			// valid same-level cache within 1.5x margin, defer its rebuild by 1 frame.
			const float defer_r = cache_margin * 1.5f;
			const bool can_defer = sc.valid && rt_ok && level_ok && size_ok &&
				(Target->m_sunStaticCacheRebuildFrame == Device.dwFrame) &&
				(Device.vCameraPosition.distance_to_sqr(sc.cam_pos) <= defer_r * defer_r);
			if (can_defer)
				use_cached_static = true;
			else
				rebuild_static_cache = true;
		}
	}
#else
	const bool stable_cascade = false;
	const bool cache_eligible = false;
	const float cache_margin = 0.f;
#endif

    float smapsize = float(o.smapsize);

#if defined(USE_DX11)
    if (RImplementation.o.ssfx_core)
        smapsize = Target->rt_sun_smap_depth[cascade_ind]->dwWidth;
#endif

	{
		PROF_EVENT("Render Cascade: Prepass", PROF_CAT(Rendering));

		// calculate view-frustum bounds in world space
		Fmatrix ex_project, ex_full, ex_full_inverse;
		{
			ex_project = Device.mProject;
			ex_full.mul(ex_project, Device.mView);
			D3DXMatrixInverse((D3DXMATRIX*)&ex_full_inverse, 0, (D3DXMATRIX*)&ex_full);
		}

		// Compute volume(s) - something like a frustum for infinite directional light
		// Also compute virtual light position and sector it is inside
		{
			FPU::m64r();
			// Lets begin from base frustum
			Fmatrix fullxform_inv = ex_full_inverse;
			//******************************* Need to be placed after cuboid built **************************

			// COP - 100 km away
			cull_COP.mad(Device.vCameraPosition, fuckingsun->direction, -tweak_COP_initial_offs);

			// Create approximate ortho-xform
			// view: auto find 'up' and 'right' vectors
			Fmatrix mdir_View, mdir_Project;
			Fvector L_dir, L_up, L_right, L_pos;
			L_pos.set(fuckingsun->position);
			L_dir.set(fuckingsun->direction).normalize();
			L_right.set(1, 0, 0);
			if (_abs(L_right.dotproduct(L_dir)) > .99f) L_right.set(0, 0, 1);
			L_up.crossproduct(L_dir, L_right).normalize();
			L_right.crossproduct(L_up, L_dir).normalize();
			mdir_View.build_camera_dir(L_pos, L_dir, L_up);


			//////////////////////////////////////////////////////////////////////////
	#ifdef	_DEBUG
			typedef FixedConvexVolume<true> t_cuboid;
	#else
			typedef FixedConvexVolume<false> t_cuboid;
	#endif

			static t_cuboid light_cuboid;
			light_cuboid.view_frustum_rays.clear();
			{
				// Initialize the first cascade rays, then each cascade will initialize rays for next one.
				if (cascade_ind == 0 || cascade.reset_chain)
				{
					Fvector3 near_p, edge_vec;
					for (int p = 0; p < 4; p++)
					{
						// 					Fvector asd = Device.vCameraDirection;
						// 					asd.mul(-2);
						// 					asd.add(Device.vCameraPosition);
						// 					near_p		= Device.vCameraPosition;//wform		(fullxform_inv,asd); //
						near_p = wform(fullxform_inv, corners[facetable[4][p]]);

						edge_vec = wform(fullxform_inv, corners[facetable[5][p]]);
						edge_vec.sub(near_p);
						edge_vec.normalize();

						light_cuboid.view_frustum_rays.push_back(sun::ray(near_p, edge_vec));
					}
				}
				else
					light_cuboid.view_frustum_rays = cascade.rays;

				light_cuboid.view_ray.P = Device.vCameraPosition;
				light_cuboid.view_ray.D = Device.vCameraDirection;
				light_cuboid.light_ray.P = L_pos;
				light_cuboid.light_ray.D = L_dir;
			}

			// THIS NEED TO BE A CONSTATNT
			Fplane light_top_plane;
			light_top_plane.build_unit_normal(L_pos, L_dir);
			float dist = light_top_plane.classify(Device.vCameraPosition);

			// In stable mode the box is centred on the camera, so double map_size to keep radius R = cascade.size
			// (plus cache_margin when static caching is enabled so camera movement stays inside the cached box)
			const float stable_radius = cascade.size + cache_margin;
			float map_size = stable_cascade ? (stable_radius * 2.f) : cascade.size;
#ifdef USE_VK
			if (ps_r2_sun_cascade_ext || stable_cascade)
			{
				// Ensure the ortho near plane stays behind the cascade when looking toward a low sun
				float min_dist = map_size + 100.f;
				if (dist < min_dist)
				{
					L_pos.mad(L_dir, -(min_dist - dist));
					mdir_View.build_camera_dir(L_pos, L_dir, L_up);
					light_cuboid.light_ray.P = L_pos;
					light_top_plane.build_unit_normal(L_pos, L_dir);
					dist = light_top_plane.classify(Device.vCameraPosition);
				}
			}

			if (stable_cascade)
			{
				// Put the camera exactly on the light axis so the ortho box is centred on it
				L_pos.mad(Device.vCameraPosition, L_dir, -dist);
				mdir_View.build_camera_dir(L_pos, L_dir, L_up);
				light_cuboid.light_ray.P = L_pos;
			}
#endif

			float z_far;
			if (stable_cascade)
			{
				// Any receiver within radius R = stable_radius of the camera has light-space depth <= dist + R.
				// Don't extend z_far to the ground from altitude, or near/mid prisms will project onto distant ground.
				const bool is_last = (cascade_ind == m_sun_cascades.size() - 1);
				z_far = dist + (is_last ? (stable_radius * 1.15f) : stable_radius);
			}
			else
			{
				float z_past_cam = map_size;
#ifdef USE_VK
				if (ps_r2_sun_cascade_ext)
				{
					float sin_e = _max(_abs(L_dir.y), 0.35f);
					float cos_e = _sqrt(_max(0.f, 1.f - sin_e * sin_e));
					float elev_factor = _min(ps_r2_sun_cascade_z_scale_max, _max(1.0f, cos_e / sin_e));
					z_past_cam = map_size * elev_factor;
				}
#endif

				z_far = dist + z_past_cam;
#ifdef USE_VK
				if (pOutdoorSector && pOutdoorSector->root())
				{
					const Fbox& level_box = pOutdoorSector->root()->vis.box;
					float cam_above_ground = _max(0.f, Device.vCameraPosition.y - level_box.min.y);
					z_far = _max(z_far, dist + z_past_cam + cam_above_ground * _abs(L_dir.y));
				}
#endif
			}

#ifdef USE_VK
			if (ps_r2_sun_cascade_ext || stable_cascade)
			{
				// Keep physical depth bias (in meters) constant as z_far widens. Stable cascades use the same
				// metres as the non-stable fit (based on cascade.size, not the doubled map_size)
				const float base_bias = cascade.bias;
				const float nominal_z_range = 500.f + cascade.size;
				const float actual_z_range = _max(1.f, z_far - 0.1f);
				effective_bias = base_bias * (nominal_z_range / actual_z_range);
			}
#endif

			D3DXMatrixOrthoOffCenterLH((D3DXMATRIX*)&mdir_Project, -map_size * 0.5f, map_size * 0.5f, -map_size * 0.5f,
																map_size * 0.5f, 0.1, z_far);

			// build viewport xform
			float view_dim = float(o.smapsize);
			Fmatrix m_viewport;
			m_viewport.identity();
			m_viewport._11 = view_dim / 2.f;
			m_viewport._22 = -view_dim / 2.f;
			m_viewport._33 = 1.0f;
			m_viewport._41 = view_dim / 2.f;
			m_viewport._42 = view_dim / 2.f;

			// VK DEBUG
			{
				static int smap_log = 0;
				if (smap_log++ < 10) {
					Msg(" VK DEBUG SMAP o.smapsize=%d, view_dim=%f", o.smapsize, view_dim);
					xrLogger::FlushLog();
				}
			}

			Fmatrix m_viewport_inv;
			m_viewport_inv.invert(m_viewport);

			// VK DEBUG
			{
				auto check_nan = [](const Fmatrix& M) {
					for(int i=0; i<4; i++) for(int j=0; j<4; j++) if(!_finite(M.m[i][j])) return true;
					return false;
				};
				if (check_nan(m_viewport)) Msg(" VK DEBUG SMAP m_viewport itself has NaN! ");
				if (check_nan(m_viewport_inv)) Msg(" VK DEBUG SMAP m_viewport_inv STILL has NaN! ");
			}

			// snap view-position to pixel
			cull_xform.mul(mdir_Project, mdir_View);
			Fmatrix cull_xform_inv;
			cull_xform_inv.invert(cull_xform);


			//		light_cuboid.light_cuboid_points.reserve		(9);
			for (int p = 0; p < 8; p++)
				light_cuboid.light_cuboid_points[p] = wform(cull_xform_inv, corners[p]);

			// only side planes
			for (int plane = 0; plane < 4; plane++)
			{
				for (int pt = 0; pt < 4; pt++)
					light_cuboid.light_cuboid_polys[plane].points[pt] = facetable[plane][pt];
			}


			Fvector lightXZshift;
			if (stable_cascade)
			{
				lightXZshift.set(0.f, 0.f, 0.f);
#ifdef USE_VK
				// Swept view volume first (most selective). The far cascade fades out by distance R in the shader.
				// Near/mid cascades shade anything inside their light-space prism, so bound the depth by the prism's
				// farthest point from the camera.
				{
					const bool is_last = (cascade_ind == m_sun_cascades.size() - 1);
					const float R = cascade.size;
					const float h = _max(dist, z_far - dist);
					const float sweep_depth = is_last ? (R * 1.01f) : _sqrt(2.f * R * R + h * h);
					Fplane swept[FRUSTUM_MAXPLANES];
					const u32 n_swept = vk_build_sun_swept_view_planes(ex_full_inverse, Device.vCameraPosition,
						Device.vCameraDirection, L_dir, sweep_depth, swept, FRUSTUM_MAXPLANES - 2);
					for (u32 i = 0; i < n_swept; i++)
						cull_planes.push_back(swept[i]);
				}
#endif
				// Outward-facing side planes of the camera-centred box; the 2-texel margin covers the snap below
				const float half = map_size * 0.5f + 2.f * map_size / float(o.smapsize);
				const Fvector axes[2] = { L_right, L_up };
				for (const Fvector& axis : axes)
				{
					for (float s : { 1.f, -1.f })
					{
						Fplane pl;
						pl.n.mul(axis, s);
						pl.d = -(pl.n.dotproduct(Device.vCameraPosition) + half);
						cull_planes.push_back(pl);
					}
				}
			}
			else
				light_cuboid.compute_caster_model_fixed(cull_planes, lightXZshift, cascade.size, cascade.reset_chain);
			Fvector proj_view = Device.vCameraDirection;
			proj_view.y = 0;
			proj_view.normalize();
			//			lightXZshift.mad(proj_view, 20);

			// Initialize rays for the next cascade
			if (cascade_ind < m_sun_cascades.size() - 1)
				m_sun_cascades[cascade_ind + 1].rays = light_cuboid.view_frustum_rays;

#ifdef _DEBUG
			static bool draw_debug = false;
			if (draw_debug && cascade_ind == 0)
				for (u32 it = 0; it < cull_planes.size(); it++)
					Target->dbg_addplane(cull_planes[it], it * 0xFFF);
#endif

			Fvector cam_shifted = L_pos;
			cam_shifted.add(lightXZshift);

			// rebuild the view transform with the shift.
			mdir_View.identity();
			mdir_View.build_camera_dir(cam_shifted, L_dir, L_up);
			cull_xform.identity();
			cull_xform.mul(mdir_Project, mdir_View);
			cull_xform_inv.invert(cull_xform);


			// Create frustum for query
			cull_frustum._clear();
			// Stable cascades: swept planes come first; drop trailing box sides if needed to leave room for the caps
			const u32 max_list_planes = stable_cascade ? u32(FRUSTUM_MAXPLANES - 2) : u32(cull_planes.size());
			for (u32 p = 0; p < cull_planes.size() && p < max_list_planes; p++)
				cull_frustum._add(cull_planes[p]);

#ifdef USE_VK
			if ((ps_r2_sun_cascade_ext || stable_cascade) && u32(cull_frustum.p_count) + 2 <= FRUSTUM_MAXPLANES)
			{
				// Cap the ortho prism to the actual [0.1, z_far] light-space depth range
				Fplane p_near, p_far;
				Fvector pt_near, pt_far, neg_dir;
				neg_dir.invert(L_dir);
				pt_near.mad(cam_shifted, L_dir, 0.1f);
				pt_far.mad(cam_shifted, L_dir, z_far);
				p_near.build_unit_normal(pt_near, neg_dir);
				p_far.build_unit_normal(pt_far, L_dir);
				cull_frustum._add(p_near);
				cull_frustum._add(p_far);
				if (rebuild_static_cache)
				{
					// View-independent box frustum (4 sides + near/far caps) so 360-deg camera rotation
					// never exposes missing static shadows from the cached depth map.
					static_cull_frustum._clear();
					const float half = map_size * 0.5f + 2.f * map_size / float(o.smapsize);
					const Fvector axes[2] = { L_right, L_up };
					for (const Fvector& axis : axes)
					{
						for (float s : { 1.f, -1.f })
						{
							Fplane pl;
							pl.n.mul(axis, s);
							pl.d = -(pl.n.dotproduct(Device.vCameraPosition) + half);
							static_cull_frustum._add(pl);
						}
					}
					static_cull_frustum._add(p_near);
					static_cull_frustum._add(p_far);
				}
			}
#endif

#ifdef USE_VK
			cached_build_L_dir = L_dir;
			cached_build_z_far = z_far;
			cached_build_dist  = dist;
#endif

			if (stable_cascade)
			{
				// Snap the world origin to a whole shadow-map texel. The box size is constant, so this alone
				// keeps rasterisation stable while the camera moves or rotates.
				Fvector origin_ndc = wform(cull_xform, Fvector().set(0.f, 0.f, 0.f));
				const float half_texels = float(o.smapsize) * 0.5f;
				const float tx = origin_ndc.x * half_texels;
				const float ty = origin_ndc.y * half_texels;
				Fmatrix snap;
				snap.translate((floorf(tx + 0.5f) - tx) / half_texels, (floorf(ty + 0.5f) - ty) / half_texels, 0.f);
				cull_xform.mulA_44(snap);
			}
			else
			{
				Fvector cam_proj = Device.vCameraPosition;
				const float align_aim_step_coef = 4.f;
				cam_proj.set(floorf(cam_proj.x / align_aim_step_coef) + align_aim_step_coef / 2,
										floorf(cam_proj.y / align_aim_step_coef) + align_aim_step_coef / 2,
										floorf(cam_proj.z / align_aim_step_coef) + align_aim_step_coef / 2);
				cam_proj.mul(align_aim_step_coef);
				Fvector cam_pixel = wform(cull_xform, cam_proj);
				cam_pixel = wform(m_viewport, cam_pixel);
				Fvector shift_proj = lightXZshift;
				cull_xform.transform_dir(shift_proj);
				m_viewport.transform_dir(shift_proj);

				const float align_granularity = 4.f;
				shift_proj.x = shift_proj.x > 0 ? align_granularity : -align_granularity;
				shift_proj.y = shift_proj.y > 0 ? align_granularity : -align_granularity;
				shift_proj.z = 0;

				cam_pixel.x = cam_pixel.x / align_granularity - floorf(cam_pixel.x / align_granularity);
				cam_pixel.y = cam_pixel.y / align_granularity - floorf(cam_pixel.y / align_granularity);
				cam_pixel.x *= align_granularity;
				cam_pixel.y *= align_granularity;
				cam_pixel.z = 0;

				cam_pixel.sub(shift_proj);

				m_viewport_inv.transform_dir(cam_pixel);
				cull_xform_inv.transform_dir(cam_pixel);
				Fvector diff = cam_pixel;
				static float sign_test = -1.f;
				diff.mul(sign_test);
				Fmatrix adjust;
				adjust.translate(diff);
				cull_xform.mulB_44(adjust);

				// --- VK DEBUG NAN TRACKER (MOVED DOWN) ---
				{
					auto check_nan = [](const Fmatrix& M) {
						for(int i=0; i<4; i++) for(int j=0; j<4; j++) if(!_finite(M.m[i][j])) return true;
						return false;
					};
					auto check_nan_vec = [](const Fvector& V) {
						return !_finite(V.x) || !_finite(V.y) || !_finite(V.z);
					};

					if (check_nan(m_viewport_inv)) Msg(" VK DEBUG SMAP m_viewport_inv has NaN! ");
					if (check_nan(cull_xform_inv)) Msg(" VK DEBUG SMAP cull_xform_inv has NaN! ");
					if (check_nan(adjust)) Msg(" VK DEBUG SMAP adjust has NaN! ");
					if (check_nan(cull_xform)) Msg(" VK DEBUG SMAP cull_xform (AFTER ADJUST) has NaN! ");
					xrLogger::FlushLog();
				}
				// ------------------------------------------
			}

#ifdef USE_VK
			if (use_cached_static)
			{
				const auto& sc = Target->m_sunStaticCache[cascade_ind];
				cull_xform     = sc.xform;
				effective_bias = sc.bias;
			}
#endif

			cascade.xform = cull_xform;

			s32 limit = smapsize - 1;
			fuckingsun->X.D.minX = 0;
			fuckingsun->X.D.maxX = limit;
			fuckingsun->X.D.minY = 0;
			fuckingsun->X.D.maxY = limit;

			// full-xform
			FPU::m24r();
		}
	}

#if defined(USE_DX11)
    bool RenderSMAP = true;

    if (RImplementation.o.ssfx_core)
    {
        if (Device.dwFrame <= m_sun_frame[cascade_ind])
            RenderSMAP = false;
        else
        {
            m_sun_frame[cascade_ind] = Device.dwFrame + ps_ssfx_sun_delay[cascade_ind];
            m_sun_savematrix[cascade_ind] = cull_xform;
        }
        fuckingsun->X.D.combine = m_sun_savematrix[cascade_ind];
    }

    if (RenderSMAP)
    {
#endif
	    // Begin SMAP-render
#if defined(USE_VK)
	const bool far_perf_cascade = ps_r2_sun_cascade_ext && cascade_ind >= u32(ps_r2_sun_cascade_cull_from);
	static const bool s_vkRenderPerf = !!strstr(Core.Params, "-vk_render_perf");
	CTimer vkShTimer;
	if (s_vkRenderPerf) vkShTimer.Start();
	const float eff_map_size = stable_cascade ? ((cascade.size + cache_margin) * 2.f) : cascade.size;
	if (cache_eligible)
	{
		phase = PHASE_SMAP;
		cascade.GMCascade.i_min_caster_radius = far_perf_cascade
			? 0.5f * ps_r2_sun_cascade_min_caster_texels * eff_map_size / float(o.smapsize)
			: 0.f;
		cascade.GMCascade.i_skip_lod_children = far_perf_cascade && !!ps_r2_sun_cascade_skip_far_lods;
		fuckingsun->X.D.combine = cull_xform;

		if (rebuild_static_cache)
		{
			{
				PROF_EVENT("Render Cascade: SMAP static cache traverse");
				cascade.GMCascade.traverse(pOutdoorSector, static_cull_frustum, cascade.cull_COP, cascade.cull_xform);
				cascade.GMCascade.r_dsgraph_capture_static();
			}
			if (s_vkRenderPerf) { g_vkShadowTravMs += vkShTimer.GetElapsed_sec() * 1000.f; vkShTimer.Start(); }

			{
				PROF_EVENT("Render Cascade: SMAP static cache render");
				const bool bStaticDeferred = cascade.GMCascade.RGraph.mapStaticPasses[0][0].size() || cascade.GMCascade.RGraph.mapStaticPasses[0][1].size();
				const bool bStaticForward  = cascade.GMCascade.RGraph.mapStaticPasses[1][0].size() || cascade.GMCascade.RGraph.mapStaticSorted.Sorted.size();
				const u32 vkMtWorkers = bStaticDeferred ? vk_ShadowMTWorkerCount(cascade.GMCascade, cascade_ind) : 0;
				// Always clear rt_smap_depth on a cache miss even if static queues are empty
				Target->phase_smap_direct(fuckingsun, SE_SUN_FAR,
					vkMtWorkers ? VK_RENDERING_CONTENTS_SECONDARY_COMMAND_BUFFERS_BIT : 0);
				RCache.set_xform_world(Fidentity);
				RCache.set_xform_view(Fidentity);
				RCache.set_xform_project(fuckingsun->X.D.combine);

				if (bStaticDeferred)
				{
					if (vkMtWorkers && Target->m_bRenderingPassActive)
					{
						VK_SH_PERF(g_vkShadowMtMs);
						vk_RenderShadowCascadeMT(cascade.GMCascade, cascade_ind, vkMtWorkers);
						Target->phase_smap_direct_end_secondary();
						RCache.set_xform_world(Fidentity);
						RCache.set_xform_view(Fidentity);
						RCache.set_xform_project(fuckingsun->X.D.combine);
					}
					else
						cascade.GMCascade.r_dsgraph_render_graph(0);
				}

				if (bStaticForward && !(far_perf_cascade && ps_r2_sun_cascade_skip_tsh))
				{
					VK_SH_PERF(g_vkShadowTshMs);
					Target->phase_smap_direct_tsh(fuckingsun, SE_SUN_FAR);
					cascade.GMCascade.r_dsgraph_render_graph(1);
					cascade.GMCascade.r_dsgraph_render_sorted();
				}
				cascade.GMCascade.RGraph.clear_static<false>();

				{
					VK_SH_PERF(g_vkShadowCacheMs);
					Target->phase_smap_copy_to_cache(cascade_ind);
				}
				auto& sc = Target->m_sunStaticCache[cascade_ind];
				sc.valid          = true;
				sc.xform          = cull_xform;
				sc.bias           = effective_bias;
				sc.cam_pos        = Device.vCameraPosition;
				sc.L_dir          = cached_build_L_dir;
				sc.size           = cascade.size;
				sc.z_far          = cached_build_z_far;
				sc.dist           = cached_build_dist;
				sc.outdoor_sector = (const void*)pOutdoorSector;
				Target->m_sunStaticCacheRebuildFrame = Device.dwFrame;
			}
			if (s_vkRenderPerf) { g_vkShadowRecMs += vkShTimer.GetElapsed_sec() * 1000.f; vkShTimer.Start(); }
		}
		else
		{
			{
				VK_SH_PERF(g_vkShadowCacheMs);
				Target->phase_smap_load_from_cache(cascade_ind);
			}
			if (s_vkRenderPerf) { g_vkShadowRecMs += vkShTimer.GetElapsed_sec() * 1000.f; vkShTimer.Start(); }
		}

		// Dynamic pass (view-swept frustum) rendered on top of the cached static depth via LOAD_OP_LOAD
		{
			PROF_EVENT("Render Cascade: SMAP dynamic traverse");
			cascade.GMCascade.traverse(pOutdoorSector, cascade.cull_frustum, cascade.cull_COP, cascade.cull_xform);
			cascade.GMCascade.r_dsgraph_capture_dynamic();
		}
		if (s_vkRenderPerf) { g_vkShadowTravMs += vkShTimer.GetElapsed_sec() * 1000.f; vkShTimer.Start(); }

		{
			PROF_EVENT("Render Cascade: SMAP dynamic render");
			const bool bDynDeferred = cascade.GMCascade.RGraph.mapDynamicPasses[0][0].size() || cascade.GMCascade.RGraph.mapDynamicPasses[0][1].size();
			const bool bDynForward  = cascade.GMCascade.RGraph.mapDynamicPasses[1][0].size() || cascade.GMCascade.RGraph.mapDynamicSorted.Sorted.size();
			const bool bGrass       = Details && Details->dtSlots && psDeviceFlags2.test(rsGrassShadow) && cascade_ind < ps_ssfx_grass_shadows.x;

			if (bDynDeferred || bDynForward || bGrass)
			{
				// Worker secondaries/pools are per (frameSlot, cascade). On a rebuild frame the static pass already
				// recorded them and the primary references them, so re-recording would corrupt the static draws.
				const u32 vkMtWorkers = (bDynDeferred && !rebuild_static_cache)
					? vk_ShadowMTWorkerCount(cascade.GMCascade, cascade_ind) : 0;
				Target->phase_smap_direct_resume(
					vkMtWorkers ? VK_RENDERING_CONTENTS_SECONDARY_COMMAND_BUFFERS_BIT : 0);
				RCache.set_xform_world(Fidentity);
				RCache.set_xform_view(Fidentity);
				RCache.set_xform_project(fuckingsun->X.D.combine);

				if (bDynDeferred)
				{
					if (vkMtWorkers && Target->m_bRenderingPassActive)
					{
						VK_SH_PERF(g_vkShadowMtMs);
						vk_RenderShadowCascadeMT(cascade.GMCascade, cascade_ind, vkMtWorkers);
						Target->phase_smap_direct_end_secondary();
						RCache.set_xform_world(Fidentity);
						RCache.set_xform_view(Fidentity);
						RCache.set_xform_project(fuckingsun->X.D.combine);
					}
					else
						cascade.GMCascade.r_dsgraph_render_graph(0);
				}

				if (bGrass)
				{
					VK_SH_PERF(g_vkShadowGrassMs);
					Details->fade_distance = dm_fade * dm_fade * ps_ssfx_grass_shadows.y;
					Details->Render();
				}

				fuckingsun->X.D.transluent = FALSE;
				if (bDynForward && !(far_perf_cascade && ps_r2_sun_cascade_skip_tsh))
				{
					VK_SH_PERF(g_vkShadowTshMs);
					fuckingsun->X.D.transluent = TRUE;
					Target->phase_smap_direct_tsh(fuckingsun, SE_SUN_FAR);
					cascade.GMCascade.r_dsgraph_render_graph(1);
					cascade.GMCascade.r_dsgraph_render_sorted();
				}
			}
			else
			{
				fuckingsun->X.D.transluent = FALSE;
			}
			cascade.GMCascade.RGraph.clear_dynamic<false>();
		}
		if (s_vkRenderPerf) g_vkShadowRecMs += vkShTimer.GetElapsed_sec() * 1000.f;
	}
	else
	{
#endif
        {
            PROF_EVENT("Render Cascade: SMAP traverse", PROF_CAT(Rendering));
            phase = PHASE_SMAP;
#ifdef USE_VK
		// Drop casters smaller than N shadow-map texels in diameter
		const float eff_map_size = stable_cascade ? (cascade.size * 2.f) : cascade.size;
		cascade.GMCascade.i_min_caster_radius = far_perf_cascade
			? 0.5f * ps_r2_sun_cascade_min_caster_texels * eff_map_size / float(o.smapsize)
			: 0.f;
		cascade.GMCascade.i_skip_lod_children = far_perf_cascade && !!ps_r2_sun_cascade_skip_far_lods;
#endif
            cascade.GMCascade.traverse(pOutdoorSector, cascade.cull_frustum, cascade.cull_COP, cascade.cull_xform);
            cascade.GMCascade.r_dsgraph_capture(false, true);
        }
#if defined(USE_VK)
	if (s_vkRenderPerf) { g_vkShadowTravMs += vkShTimer.GetElapsed_sec() * 1000.f; vkShTimer.Start(); }
#endif

        // Finalize & Cleanup
        {
            PROF_EVENT("Render Cascade: SMAP Finalize", PROF_CAT(Rendering));

            fuckingsun->X.D.combine = cull_xform;

            // Render shadow-map
            //. !!! We should clip based on shrinked frustum (again)
            {
                bool bDeffered_Shadows = cascade.GMCascade.RGraph.mapStaticPasses[0][0].size() || cascade.GMCascade.RGraph.mapDynamicPasses[0][0].size();
                bool bForward_Shadows = cascade.GMCascade.RGraph.mapStaticPasses[1][0].size() || cascade.GMCascade.RGraph.mapDynamicPasses[1][0].size() || cascade.GMCascade.RGraph.mapStaticSorted.Sorted.size() || cascade.GMCascade.RGraph.mapDynamicSorted.Sorted.size();
                const bool bGrassShadows = Details && Details->dtSlots && psDeviceFlags2.test(rsGrassShadow) && cascade_ind < ps_ssfx_grass_shadows.x;
#if RENDER==R_R2
                if (bDeffered_Shadows || bForward_Shadows || bGrassShadows)
#else
                if (bDeffered_Shadows || bForward_Shadows)
#endif
                {
    #if defined(USE_DX10) || defined(USE_DX11)
                    PIX_EVENT(SE_SUN_SMAP);
    #endif
#if defined(USE_VK)
                    // Increment 14 Pass 4: record the priority-0 caster graph on ttapi workers.
                    const u32 vkMtWorkers = vk_ShadowMTWorkerCount(cascade.GMCascade, cascade_ind);
                    Target->phase_smap_direct(fuckingsun, SE_SUN_FAR,
                        vkMtWorkers ? VK_RENDERING_CONTENTS_SECONDARY_COMMAND_BUFFERS_BIT : 0);
                    RCache.set_xform_world(Fidentity);
                    RCache.set_xform_view(Fidentity);
                    RCache.set_xform_project(fuckingsun->X.D.combine);
                    if (vkMtWorkers && Target->m_bRenderingPassActive)
                    {
                        VK_SH_PERF(g_vkShadowMtMs);
                        vk_RenderShadowCascadeMT(cascade.GMCascade, cascade_ind, vkMtWorkers);
                        // Grass/tsh below reopen the smap lazily (LOAD) on the primary.
                        Target->phase_smap_direct_end_secondary();
                        RCache.set_xform_world(Fidentity);
                        RCache.set_xform_view(Fidentity);
                        RCache.set_xform_project(fuckingsun->X.D.combine);
                    }
                    else
                        cascade.GMCascade.r_dsgraph_render_graph(0);
#else
    #if defined(USE_DX11)
                    Target->phase_smap_direct(fuckingsun, RImplementation.o.ssfx_core ? cascade_ind : SE_SUN_FAR);
    #else
                    Target->phase_smap_direct(fuckingsun, SE_SUN_FAR);
    #endif
                    RCache.set_xform_world(Fidentity);
                    RCache.set_xform_view(Fidentity);
                    RCache.set_xform_project(fuckingsun->X.D.combine);
                    cascade.GMCascade.r_dsgraph_render_graph(0);
#endif

                    if (bGrassShadows)
                    {
                    VK_SH_PERF(g_vkShadowGrassMs); // guard with an #if defined(USE_VK)?
    #if defined(USE_DX10) || defined(USE_DX11)
                        PIX_EVENT(SE_SUN_SMAP_GRASS);
    #endif
                        Details->fade_distance = dm_fade * dm_fade * ps_ssfx_grass_shadows.y;
                        Details->Render();
                    }

                    fuckingsun->X.D.transluent = FALSE;
#ifdef USE_VK
                if (bForward_Shadows && !(far_perf_cascade && ps_r2_sun_cascade_skip_tsh))
#else
                    if (bForward_Shadows)
#endif
                    {
                    VK_SH_PERF(g_vkShadowTshMs);
                    fuckingsun->X.D.transluent = TRUE;
                    Target->phase_smap_direct_tsh(fuckingsun, SE_SUN_FAR);
                    cascade.GMCascade.r_dsgraph_render_graph(1);			// normal level, secondary priority
                    cascade.GMCascade.r_dsgraph_render_sorted();			// strict-sorted geoms
                }
            }
        }

        // End SMAP-render
    }
#if defined(USE_DX11)
    }
#endif

#if defined(USE_VK)
	if (s_vkRenderPerf) g_vkShadowRecMs += vkShTimer.GetElapsed_sec() * 1000.f;
	}
#endif

	// Accumulate
	PROF_EVENT("Render Cascade: Accumulate", PROF_CAT(Rendering));
	Target->phase_accumulator();

#if defined(USE_DX10) || defined(USE_DX11)
	if (Target->use_minmax_sm_this_frame())
	{
#if defined(USE_DX10) || defined(USE_DX11)
		PIX_EVENT(SE_SUN_NEAR_MINMAX_GENERATE);
#endif
		Target->create_minmax_SM();
	}
#endif

#if defined(USE_DX10) || defined(USE_DX11)
	PIX_EVENT(SE_SUN_NEAR);
#endif

	if (cascade_ind == 0)
		Target->accum_direct_cascade(SE_SUN_NEAR, cascade.xform, cascade.xform,
		                             effective_bias);
	else if (cascade_ind < m_sun_cascades.size() - 1)
		Target->accum_direct_cascade(SE_SUN_MIDDLE, cascade.xform,
		                             m_sun_cascades[cascade_ind - 1].xform, effective_bias);
	else
		Target->accum_direct_cascade(SE_SUN_FAR, cascade.xform,
		                             m_sun_cascades[cascade_ind - 1].xform, effective_bias);

	// Restore XForms
	RCache.set_xform_world(Fidentity);
	RCache.set_xform_view(Device.mView);
	RCache.set_xform_project(Device.mProject);
}
