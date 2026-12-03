#pragma once

#include "Curves/CurveFloat.h"
#include "AlphaBlend.h"
#include "SoulLadderTimeline.generated.h"

UENUM(BlueprintType)
enum class ELadderBand : uint8 { Ground, BottomTransfer, Rungs, TopTransfer };

class UAnimSequence;

USTRUCT(BlueprintType)
struct FLadderMotionKey
{
    GENERATED_BODY()
    UPROPERTY(EditAnywhere) float Cursor=0;
    // Ladder-local position in cm; Z is relative to a standing capsule on the lower floor.
    UPROPERTY(EditAnywhere) FVector Center=FVector::ZeroVector;
    UPROPERTY(EditAnywhere) float Facing=0;
    UPROPERTY(EditAnywhere) float ViewYaw=0;
    UPROPERTY(EditAnywhere) float ViewPitch=0;
    // Camera displacement from capsule center in the evaluated view axes.
    UPROPERTY(EditAnywhere) FVector EyeOffset=FVector::ZeroVector;
};

USTRUCT(BlueprintType)
struct FLadderTimelineEvent
{
    GENERATED_BODY()
    UPROPERTY(EditAnywhere) float Time=0;
    UPROPERTY(EditAnywhere) FName Name;
};

USTRUCT(BlueprintType)
struct FLadderTimeline
{
    GENERATED_BODY()
    UPROPERTY(EditAnywhere) FName Clip;
    UPROPERTY(EditAnywhere) TObjectPtr<UAnimSequence> Source;
    UPROPERTY(EditAnywhere) float Duration=1;
    UPROPERTY(EditAnywhere) float StartCursor=0;
    UPROPERTY(EditAnywhere) TArray<FLadderMotionKey> Motion;
    UPROPERTY(EditAnywhere) TArray<FLadderMotionKey> RefaceMotion;
    UPROPERTY(EditAnywhere) float BlendIn=.25f;
    UPROPERTY(EditAnywhere) EAlphaBlendOption InShape=EAlphaBlendOption::HermiteCubic;
    UPROPERTY(EditAnywhere) float BlendOut=.25f;
    UPROPERTY(EditAnywhere) EAlphaBlendOption OutShape=EAlphaBlendOption::HermiteCubic;
    UPROPERTY(EditAnywhere) FRuntimeFloatCurve Rate;
    UPROPERTY(EditAnywhere) float ApproachWarpStart=0;
    UPROPERTY(EditAnywhere) float ApproachWarpEnd=0;
    UPROPERTY(EditAnywhere) float WarpStart=0;
    UPROPERTY(EditAnywhere) float WarpEnd=1;
    UPROPERTY(EditAnywhere) float IKStart=0;
    UPROPERTY(EditAnywhere) float IKEnd=0;
    UPROPERTY(EditAnywhere) float CameraStart=0;
    UPROPERTY(EditAnywhere) float CameraEnd=0;
    UPROPERTY(EditAnywhere) float CameraKey=0;
    UPROPERTY(EditAnywhere) float CameraYaw=0;
    UPROPERTY(EditAnywhere) float CameraDistance=350;
    UPROPERTY(EditAnywhere) TArray<FLadderTimelineEvent> Events;
};




