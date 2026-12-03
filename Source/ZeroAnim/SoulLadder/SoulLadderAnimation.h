#pragma once

#include "Animation/AnimInstance.h"
#include "AlphaBlend.h"
#include "SoulLadderAssets.h"
#include "SoulLadderAnimation.generated.h"

class UAnimSequence;

// All inputs are latched together before parallel animation evaluation.
UCLASS(Transient, Blueprintable)
class ZEROANIM_API USoulLadderAnimation : public UAnimInstance
{
    GENERATED_BODY()
public:
    UPROPERTY(Transient) TObjectPtr<UAnimSequence> Primary;
    UPROPERTY(Transient) TObjectPtr<UAnimSequence> Secondary;
    float PrimaryTime = 0, SecondaryTime = 0, SecondaryWeight = 0, PoseWeight = 0;
    TArray<FTransform> GroundLocalPose;
    uint32 GroundPoseRevision = 0;
    FVector ContactOffset[4]{};
    FTransform LadderFrame;
    UPROPERTY(Transient) TObjectPtr<UAnimSequence> GripPose;
    bool bSliding=false, bUpCycle=false, bCurveHandIK=false, bTopVaultGrab=false, bSideRailRight=false;
    int32 LastRung=0;
    float RungPitch=50.f, RungBaseZ=30.f;
    int32 HintRung[2]{-1,-1};
    float HandIKScale[2]{1.f,1.f};
    FLadderContactStyle ContactStyle;
    bool bCurveSideRailRight = false;
    float SideRailWeight=0.f;
    double CapsuleZ=0;
    float ContactWeight[4]{};
    // Diagnostic telemetry written during pose evaluation for automated anti-yank, foot smoothness, & curve verification.
    FVector LastIKOffsetLadder[2]{FVector::ZeroVector,FVector::ZeroVector};
    float LastAttachWeight[2]{0.f,0.f};
    float LastCurveWeight[2]{0.f,0.f};
    int32 LastActiveRung[2]{-1,-1};
    FVector LastFootIKOffsetLadder[2]{FVector::ZeroVector,FVector::ZeroVector};
    float ReturnDuration=0, ReturnAge=0, ReturnRate=1;
    EAlphaBlendOption ReturnShape=EAlphaBlendOption::Linear;
protected:
    virtual FAnimInstanceProxy* CreateAnimInstanceProxy() override;
    virtual void DestroyAnimInstanceProxy(FAnimInstanceProxy* Proxy) override;
};
