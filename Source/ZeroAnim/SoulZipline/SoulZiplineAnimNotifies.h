#pragma once

#include "Animation/AnimNotifies/AnimNotify.h"
#include "Animation/AnimNotifies/AnimNotifyState.h"
#include "SoulZiplineAnimNotifies.generated.h"

UCLASS(meta=(DisplayName="Zipline Warp"))
class ZEROANIM_API UAnimNotifyState_ZiplineWarp : public UAnimNotifyState
{
    GENERATED_BODY()
};

UENUM(BlueprintType)
enum class EZiplineEventKind : uint8 { Cue, CueLoop, FadeOutFriction, MountFeedback, Marker, RestoreCollision, EnterFalling };

UCLASS(meta=(DisplayName="Zipline Event"))
class ZEROANIM_API UAnimNotify_ZiplineEvent : public UAnimNotify
{
    GENERATED_BODY()
public:
    UPROPERTY(EditAnywhere, Category="Zipline") EZiplineEventKind Kind = EZiplineEventKind::Cue;
    UPROPERTY(EditAnywhere, Category="Zipline") FName EventName;
    UPROPERTY(EditAnywhere, Category="Zipline", meta=(ClampMin="0")) float FadeOutDuration = 0.5f;
    UPROPERTY(EditAnywhere, Category="Zipline") bool bEnableCancelWindow = false;
};
