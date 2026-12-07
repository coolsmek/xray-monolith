#include "common.h"

//////////////////////////////////////////////////////////////////////////////////////////
#ifdef USE_VK
// VK feeds a screen-space fullscreen quad (FVF::TL): P.xy = screen pos (matches combine_1.vs);
// TEXCOORD0 = [0,1] screen UV.
struct v_accum_vk
{
	float4 P     : POSITIONT;   // xy = screen pos (matches combine_1.vs input space)
	float4 color : COLOR;
	float2 uv    : TEXCOORD0;   // [0,1] screen-space tc
};

v2p_volume main ( v_accum_vk I )
{
	v2p_volume O;
	O.hpos = float4( I.P.x, -I.P.y, I.P.z, 1 );   // same transform as combine_1.vs
	O.tc   = float4( I.uv.x, I.uv.y, 0, 1 );  // PS does tc.xy/tc.w -> (u,v)
#ifdef USE_SJITTER
	O.tcJ  = float4( I.uv.x, I.uv.y, 0, 1 );
#endif
	return O;
}
#else
v2p_volume main ( float4 P: POSITION )
{
	v2p_volume O;
	O.hpos = P;
	O.tc   = P;
#ifdef USE_SJITTER
	O.tcJ  = P;
#endif
	return O;
}
#endif
FXVS;
