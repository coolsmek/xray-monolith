#include "stdafx.h"
#pragma hdrstop

#include "blender_gamma_correct.h"

CBlender_gamma_correct::CBlender_gamma_correct() { description.CLS = 0; }
CBlender_gamma_correct::~CBlender_gamma_correct() {}

void CBlender_gamma_correct::Compile(CBlender_Compile& C)
{
    IBlender::Compile(C);

    C.r_Pass("stub_screen_space", "gamma_correct", FALSE, FALSE, FALSE);

    switch (C.iElement)
    {
    case 0: {
        C.r_dx10Texture("s_base", "$user$gamma_scratch");
    } break;
    }

    C.r_dx10Sampler("smp_rtlinear");
    C.r_End();
}
