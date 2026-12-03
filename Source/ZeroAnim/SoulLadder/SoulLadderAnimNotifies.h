#pragma once

#include "Animation/AnimNotifies/AnimNotify.h"
#include "Animation/AnimNotifies/AnimNotifyState.h"
#include "SoulLadderAnimNotifies.generated.h"

UCLASS(meta=(DisplayName="Ladder Leap Warp"))
class ZEROANIM_API UAnimNotifyState_LadderLeapWarp : public UAnimNotifyState
{
    GENERATED_BODY()
public:
    UPROPERTY(EditAnywhere, Category="Ladder", meta=(ClampMin="0", ClampMax="1")) int32 HandSide = 1;
    UPROPERTY(EditAnywhere, Category="Ladder") float CatchSampleTime = 0.60f;
    UPROPERTY(EditAnywhere, Category="Ladder") float EntryCutoffTime = 0.50f;
    UPROPERTY(EditAnywhere, Category="Ladder") bool bUseMidPalmOffset = true;
    UPROPERTY(EditAnywhere, Category="Ladder") float HintSwitchTime = -1.f;
    UPROPERTY(EditAnywhere, Category="Ladder") float LatchTime = -1.f;
    UPROPERTY(EditAnywhere, Category="Ladder", meta=(ClampMin="0")) float MaxWarpCm = 25.f;
};

UCLASS(meta=(DisplayName="Ladder Allow Reverse"))
class ZEROANIM_API UAnimNotifyState_LadderAllowReverse : public UAnimNotifyState
{
    GENERATED_BODY()
public:
    UPROPERTY(EditAnywhere, Category="Ladder") float TriggerTime = -1.f;
};

UCLASS(meta=(DisplayName="Ladder Event"))
class ZEROANIM_API UAnimNotify_LadderEvent : public UAnimNotify
{
    GENERATED_BODY()
public:
    UPROPERTY(EditAnywhere, Category="Ladder") FName EventName;
};
