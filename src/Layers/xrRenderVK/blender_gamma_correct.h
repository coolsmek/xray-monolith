#pragma once

class CBlender_gamma_correct : public IBlender
{
public:
    virtual LPCSTR getComment() { return "INTERNAL: final gamma/brightness/contrast correction"; }
    virtual BOOL canBeDetailed() { return FALSE; }
    virtual BOOL canBeLMAPped() { return FALSE; }

    virtual void Compile(CBlender_Compile& C);

    CBlender_gamma_correct();
    virtual ~CBlender_gamma_correct();
};
