#include "SoulZiplineAssets.h"
#include "Chooser.h"
#include "Animation/AnimSequence.h"
#include "SoulZiplineAnimNotifies.h"

const UZiplineActionAsset* UZiplineActionAsset::Choose(const UChooserTable* Table, FZiplineChooserContext Context)
{
    if (!Table) return nullptr;
    FChooserEvaluationContext EvalContext;
    EvalContext.AddStructParam(Context);
    const UZiplineActionAsset* Action = nullptr;
    UChooserTable::EvaluateChooser(EvalContext, Table, FObjectChooserBase::FObjectChooserIteratorCallback::CreateLambda(
        [&Action](UObject* Result)
        {
            Action = Cast<UZiplineActionAsset>(Result);
            return FObjectChooserBase::EIteratorStatus::Stop;
        }));
    return Action;
}

FVector UZiplineActionAsset::RootTravel(float Time) const
{
    if (!Source) return FVector::ZeroVector;
    const FVector Start = Source->ExtractRootTrackTransform(FAnimExtractContext(0.), nullptr).GetTranslation();
    const FVector Current = Source->ExtractRootTrackTransform(FAnimExtractContext(double(Time)), nullptr).GetTranslation();
    return FRotator(0, -90, 0).RotateVector(Current - Start);
}

float UZiplineActionAsset::EvalRate(float Time) const
{
    return Rate.GetRichCurveConst()->Eval(Time, 1.f);
}

float UZiplineActionAsset::EvalGripWeight(float Time) const
{
    static const FName GripCurve(TEXT("IK_ZiplineGrip"));
    if (!Source || !Source->HasCurveData(GripCurve, false)) return 0.f;
    return FMath::Clamp(Source->EvaluateCurveData(GripCurve, FAnimExtractContext(double(Time)), false), 0.f, 1.f);
}

bool UZiplineActionAsset::FindWarpWindow(float& OutBegin, float& OutEnd) const
{
    OutBegin = OutEnd = 0.f;
    if (!Source) return false;
    for (const FAnimNotifyEvent& Event : Source->Notifies)
    {
        if (Cast<UAnimNotifyState_ZiplineWarp>(Event.NotifyStateClass))
        {
            OutBegin = Event.GetTime();
            OutEnd = Event.EndLink.GetTime();
            return OutEnd > OutBegin;
        }
    }
    return false;
}
