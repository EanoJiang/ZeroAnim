#pragma once

#include "Animation/AnimInstance.h"
#include "SoulZiplineAnimation.generated.h"

class UAnimSequence;
UENUM(BlueprintType)
enum class ESoulClip : uint8 { Idle, TurnLeft, TurnRight, Mount, Ride, Dismount };

UCLASS(Transient,Blueprintable)
class ZEROANIM_API USoulZiplineAnimation : public UAnimInstance
{
    GENERATED_BODY()
public:
    USoulZiplineAnimation();
    void Show(ESoulClip Clip,float SourceTime,float BlendSeconds);
    void ResumeLocomotion();
    FVector RootTravel(ESoulClip Clip,float Time) const;
    FVector GripCenterLocal() const;
    FVector PalmOffset(bool bRight) const;
    UAnimSequence* Sequence(ESoulClip Clip) const;
    bool bYuYao=false, bTraversing=false;
    ESoulClip RequestedClip=ESoulClip::Idle;
    float RequestedTime=0,RequestedBlend=0,GripWeight=0;
    FVector GripTargets[2]{};
protected:
    virtual FAnimInstanceProxy* CreateAnimInstanceProxy() override;
    virtual void DestroyAnimInstanceProxy(FAnimInstanceProxy* Proxy) override;
private:
    UPROPERTY() TArray<TObjectPtr<UAnimSequence>> SourceClips;
    UPROPERTY() TArray<TObjectPtr<UAnimSequence>> MannyClips;
    UPROPERTY() TArray<TObjectPtr<UAnimSequence>> YuYaoClips;
};
