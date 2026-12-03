#pragma once

#include "Curves/CurveFloat.h"
#include "Engine/DataAsset.h"
#include "SoulZiplineAssets.generated.h"

class UAnimSequence;
class UChooserTable;

UENUM(BlueprintType)
enum class ESoulClip : uint8 { Idle, TurnLeft, TurnRight, Mount, Ride, Dismount };

UENUM(BlueprintType)
enum class EZiplineQueryPhase : uint8 { Entry, Mount, Ride, Dismount };

USTRUCT(BlueprintType)
struct FZiplineChooserContext
{
    GENERATED_BODY()
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Zipline") EZiplineQueryPhase QueryPhase = EZiplineQueryPhase::Entry;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Zipline") float EntryYawDelta = 0.f;
};

USTRUCT(BlueprintType)
struct FZiplineGripStyle
{
    GENERATED_BODY()
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Zipline") FVector GripCenterLocal = FVector(2.88, 32.76, 206.61);
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Zipline") FVector LeftPalmOffset = FVector(7.970, -1.179, -1.734);
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Zipline") FVector RightPalmOffset = FVector(-7.570, 0.603, 1.709);
};

UCLASS(BlueprintType)
class ZEROANIM_API UZiplineActionAsset : public UPrimaryDataAsset
{
    GENERATED_BODY()
public:
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Zipline") FName ActionId;
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Zipline") ESoulClip Phase = ESoulClip::Mount;
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Zipline") TObjectPtr<UAnimSequence> Source;
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Zipline") TObjectPtr<UAnimSequence> Clip;
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Zipline", meta=(ClampMin="0.001")) float Duration = 1.f;
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Zipline", meta=(ClampMin="0")) float BlendIn = 0.2f;
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Zipline") bool bLooping = false;
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Zipline") FRuntimeFloatCurve Rate;

    static const UZiplineActionAsset* Choose(const UChooserTable* Table, FZiplineChooserContext Context);
    FVector RootTravel(float Time) const;
    float EvalRate(float Time) const;
    float EvalGripWeight(float Time) const;
    bool FindWarpWindow(float& OutBegin, float& OutEnd) const;
};
