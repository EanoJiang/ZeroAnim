#pragma once

#include "Engine/DataAsset.h"
#include "SoulLadderTimeline.h"
#include "SoulLadderAssets.generated.h"

class UChooserTable;

UENUM(BlueprintType)
enum class ELadderActionRole : uint8 { BottomEntry, TopEntry, UpLoop, DownLoop, TopExit, BottomExit };

UENUM(BlueprintType)
enum class ELadderQueryPhase : uint8 { Entry, Loop, Exit };

USTRUCT(BlueprintType)
struct FLadderChooserContext
{
    GENERATED_BODY()
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Ladder") ELadderQueryPhase QueryPhase = ELadderQueryPhase::Entry;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Ladder") bool bDescending = false;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Ladder") bool bAlternateVariant = false;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Ladder") float ApproachX = 0.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Ladder") float ApproachY = 0.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Ladder") float Speed2D = 0.f;
};

USTRUCT(BlueprintType)
struct FLadderContactStyle
{
    GENERATED_BODY()
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Ladder") double PalmTargetZOff = 2.3;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Ladder") double PalmX = -7.0;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Ladder") double RailX = -12.5;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Ladder") double RailY = 40.0;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Ladder") double FootRungTopOffset = 5.5;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Ladder") double MidPalmZOffset = 150.5;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Ladder") double EndPalmZOffset = 151.0;
};

UCLASS(BlueprintType)
class ZEROANIM_API ULadderActionAsset : public UPrimaryDataAsset
{
    GENERATED_BODY()
public:
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Ladder") FName ActionId;
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Ladder") ELadderActionRole Role = ELadderActionRole::BottomEntry;
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Ladder") ELadderBand Band = ELadderBand::BottomTransfer;
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Ladder") FLadderTimeline Timeline;
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Ladder") TObjectPtr<UAnimSequence> Clip;

    static const ULadderActionAsset* Choose(const UChooserTable* Table, FLadderChooserContext Context);
};
