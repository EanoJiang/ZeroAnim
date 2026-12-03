#include "SoulLadderAssets.h"
#include "Chooser.h"

const ULadderActionAsset* ULadderActionAsset::Choose(const UChooserTable* Table, FLadderChooserContext Context)
{
    if (!Table) return nullptr;
    FChooserEvaluationContext EvalContext;
    EvalContext.AddStructParam(Context);
    const ULadderActionAsset* Action = nullptr;
    UChooserTable::EvaluateChooser(EvalContext, Table, FObjectChooserBase::FObjectChooserIteratorCallback::CreateLambda(
        [&Action](UObject* Result)
        {
            Action = Cast<ULadderActionAsset>(Result);
            return FObjectChooserBase::EIteratorStatus::Stop;
        }));
    return Action;
}
