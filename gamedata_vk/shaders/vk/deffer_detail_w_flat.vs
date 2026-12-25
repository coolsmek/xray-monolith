// VK override of r3\deffer_detail_w_flat.vs: DX11 instanced path (StructuredBuffer + SV_InstanceID).
// detail_buffer is bound by xrRenderVK as a dynamic storage buffer at VK_VS_STORAGE_BINDING (96).
#include "common.h"

uniform float4 consts; // {1/quant,1/quant,diffusescale,ambient}
uniform float4 wave; // cx,cy,cz,tm
uniform float4 dir2D; 

// Matches the CPU struct in vk_DetailManager_VS.cpp (48-byte stride).
struct InstanceData
{
	float3 hpb;
	float scale;
	float3 pos;
	float hemi;
	float4 exdata;
};

[[vk::binding(96)]] StructuredBuffer<InstanceData> detail_buffer;

// Per-model VB layout built by CDetail::Load (FLOAT4 POSITION + FLOAT2 TEXCOORD0).
struct v_detail_vk
{
	float4 pos : POSITION; // (x,y,z,frac)
	float2 tc : TEXCOORD0;
};

float3x3 setMatrix (float3 hpb)
{  
  float _ch, _cp, _cb, _sh, _sp, _sb, _cc, _cs, _sc, _ss;

  sincos(hpb.x, _sh, _ch);
  sincos(hpb.y, _sp, _cp);
  sincos(hpb.z, _sb, _cb);

  _cc = _ch*_cb; _cs = _ch*_sb; _sc = _sh*_cb; _ss = _sh*_sb;

  return float3x3(_cc-_sp*_ss, _sp*_sc+_cs, -_cp*_sh,
        -_cp*_sb, 	 _cp*_cb,	  _sp,
        _sp*_cs+_sc, _ss-_sp*_cc, _cp*_ch);
};

v2p_flat main (v_detail_vk v, uint instance_id : SV_InstanceID)
{
  v2p_flat O;

  InstanceData det = detail_buffer[instance_id];

  float3x3 mmhpb = setMatrix(det.hpb);

  float hemi = abs(det.hemi);
  float sun = sign(det.hemi)*0.25f+0.25f;

  float4 m0 = float4(mmhpb[0]*det.scale, det.pos.x);
  float4 m1 = float4(mmhpb[1]*det.scale, det.pos.y);
  float4 m2 = float4(mmhpb[2]*det.scale, det.pos.z);

  // Transform pos to world coords
  float4 pos;
  pos.x = dot(m0, float4(v.pos.xyz, 1.0));
  pos.y = dot(m1, float4(v.pos.xyz, 1.0));
  pos.z = dot(m2, float4(v.pos.xyz, 1.0));
  pos.w = 1.0f;

  // Treewave
  float fractional = v.pos.w;

  float H = v.pos.y * length(m1.xyz); // height of vertex (scaled)
  float dp = calc_cyclic(dot(pos, wave));  
  float inten = H * dp;
  float2 result = calc_xz_wave(dir2D.xz * inten, fractional);
  pos = float4(pos.x + result.x, pos.y, pos.z + result.y, 1.0f);

  float3 Pe = mul(m_WV, pos);

  // Normal in world coords
  float3 norm;
  norm.x = pos.x - m0.w;
  norm.y = pos.y - m1.w + .75f; // avoid zero
  norm.z = pos.z - m2.w;

  O.tcdh = float4(v.tc.xy, hemi, sun);

  // Final out
  float4 Pp = mul(m_WVP, pos);
  O.hpos = Pp;
  float3 orig = mul(m_WV, normalize(norm));

  O.N = lerp(orig, mul((float3x3)m_WV, v.pos.xyz), 0.25);

#if defined(USE_R2_STATIC_SUN)
  O.tcdh.w = sun; // (,,,dir-occlusion)
#endif
  O.position = float4(Pe, hemi);

  return O;
};
FXVS;
