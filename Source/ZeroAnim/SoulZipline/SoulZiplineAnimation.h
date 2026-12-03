#pragma once

#include "Animation/AnimInstance.h"
#include "SoulZiplineAssets.h"
#include "SoulZiplineAnimation.generated.h"

UCLASS(Transient,Blueprintable)
class ZEROANIM_API USoulZiplineAnimation : public UAnimInstance
{
    GENERATED_BODY()
public:
    void ShowAction(UAnimSequence* DisplayClip, UAnimSequence* ClosedHandsClip, ESoulClip ClipId, float SourceTime, float BlendSeconds);
    void ResumeLocomotion();
    UAnimSequence* GetCurrentSequence() const { return RequestedSequence; }
    FVector GripCenterLocal() const { return GripStyle.GripCenterLocal; }
    FVector PalmOffset(bool bRight) const { return bRight ? GripStyle.RightPalmOffset : GripStyle.LeftPalmOffset; }
    UPROPERTY(EditDefaultsOnly, Category="Zipline") float LocomotionBlendOut = 0.24f;
    FZiplineGripStyle GripStyle;
    UPROPERTY(Transient) TObjectPtr<UAnimSequence> RequestedSequence;
    UPROPERTY(Transient) TObjectPtr<UAnimSequence> ClosedHandsSequence;
    bool bTraversing=false;
    ESoulClip RequestedClip=ESoulClip::Idle;
    float RequestedTime=0,RequestedBlend=0,GripWeight=0;
    FVector GripTargets[2]{};
protected:
    virtual FAnimInstanceProxy* CreateAnimInstanceProxy() override;
    virtual void DestroyAnimInstanceProxy(FAnimInstanceProxy* Proxy) override;
};
