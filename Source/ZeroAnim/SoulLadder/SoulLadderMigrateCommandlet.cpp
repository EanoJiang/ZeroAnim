#include "SoulLadderMigrateCommandlet.h"

#if WITH_EDITOR
#include "SoulLadder.h"
#include "SoulLadderAnimNotifies.h"
#include "SoulLadderChooserScenarios.h"
#include "../HoloCharacterStand.h"
#include "../HoloCharacterSwitchManager.h"
#include "Animation/AnimData/IAnimationDataController.h"
#include "Animation/AnimSequence.h"
#include "Animation/Skeleton.h"
#include "AssetCompilingManager.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "BoolColumn.h"
#include "Chooser.h"
#include "Engine/Blueprint.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "EnumColumn.h"
#include "FloatRangeColumn.h"
#include "Misc/DataValidation.h"
#include "Misc/PackageName.h"
#include "ObjectChooser_Asset.h"
#include "UObject/SavePackage.h"

namespace SoulLadderMigration
{
using Phase = ELadderQueryPhase;
using Cell = EBoolColumnCellValue;
constexpr Cell Yes = Cell::MatchTrue, No = Cell::MatchFalse, Any = Cell::MatchAny;
struct FRange
{
    TOptional<float> Min, Max;
};
const FRange All{}, Front{{}, 0.f}, Positive{0.f, {}}, RunX{80.01f, {}}, RunSpeed{160.01f, {}};

struct FActionSpec
{
    FName Id;
    ELadderActionRole Role;
    ELadderBand Band;
};
const FActionSpec ActionSpecs[] = {
    {TEXT("Start_Top_02"), ELadderActionRole::TopEntry, ELadderBand::TopTransfer},
    {TEXT("Start_Top"), ELadderActionRole::TopEntry, ELadderBand::TopTransfer},
    {TEXT("Start_BottomFront"), ELadderActionRole::BottomEntry, ELadderBand::BottomTransfer},
    {TEXT("Start_BottomBack_Left_Run"), ELadderActionRole::BottomEntry, ELadderBand::BottomTransfer},
    {TEXT("Start_BottomBack_Left"), ELadderActionRole::BottomEntry, ELadderBand::BottomTransfer},
    {TEXT("Start_BottomBack_Right_Run"), ELadderActionRole::BottomEntry, ELadderBand::BottomTransfer},
    {TEXT("Start_BottomBack_Right"), ELadderActionRole::BottomEntry, ELadderBand::BottomTransfer},
    {TEXT("Loop_Up_1"), ELadderActionRole::UpLoop, ELadderBand::Rungs},
    {TEXT("Loop_Down_1"), ELadderActionRole::DownLoop, ELadderBand::Rungs},
    {TEXT("End_Up_1"), ELadderActionRole::TopExit, ELadderBand::TopTransfer},
    {TEXT("End_Down_1"), ELadderActionRole::BottomExit, ELadderBand::BottomTransfer}
};
const FString DataRoot = TEXT("/Game/SoulLadder/Data/");

template<class T>
T* LoadAsset(const FString& Path)
{
    return LoadObject<T>(nullptr, *(Path + TEXT(".") + FPackageName::GetLongPackageAssetName(Path)));
}

template<class T>
T* EditAsset(const FString& Path)
{
    if (FPackageName::DoesPackageExist(Path))
    {
        T* Asset = LoadAsset<T>(Path);
        if (!Asset) UE_LOG(LogTemp, Error, TEXT("Existing package does not contain the expected asset: %s"), *Path);
        return Asset;
    }
    UPackage* Package = CreatePackage(*Path);
    T* Asset = NewObject<T>(Package, *FPackageName::GetLongPackageAssetName(Path), RF_Public | RF_Standalone | RF_Transactional);
    FAssetRegistryModule::AssetCreated(Asset);
    return Asset;
}

bool SaveAsset(UObject* Asset)
{
    UPackage* Package = Asset->GetPackage();
    Package->MarkPackageDirty();
    const FString Filename = FPackageName::LongPackageNameToFilename(Package->GetName(),
        Asset->IsA<UWorld>() ? FPackageName::GetMapPackageExtension() : FPackageName::GetAssetPackageExtension());
    FSavePackageArgs Args;
    Args.TopLevelFlags = RF_Standalone;
    if (UPackage::SavePackage(Package, Asset, *Filename, Args)) return true;
    UE_LOG(LogTemp, Error, TEXT("Failed to save %s"), *Filename);
    return false;
}

template<class Column, class Property>
Column& AddColumn(UChooserTable* Table, FName Field)
{
    auto& Data = Table->ColumnsStructs.AddDefaulted_GetRef();
    Data.InitializeAs<Column>();
    Column& Result = Data.GetMutable<Column>();
    Result.InputValue.template InitializeAs<Property>();
    auto& Binding = Result.InputValue.template GetMutable<Property>().Binding;
    Binding.ContextIndex = 0;
    Binding.PropertyBindingChain = { Field };
    return Result;
}

void AddRangeCell(FFloatRangeColumn& Column, const FRange& Range)
{
    auto& CellRange = Column.RowValues.AddDefaulted_GetRef();
    CellRange.bNoMin = !Range.Min.IsSet();
    CellRange.bNoMax = !Range.Max.IsSet();
    CellRange.Min = Range.Min.Get(0.f);
    CellRange.Max = Range.Max.Get(0.f);
}

void AddAssetResult(UChooserTable* Table, UObject* Asset)
{
    auto& Result = Table->ResultsStructs.AddDefaulted_GetRef();
    Result.InitializeAs<FAssetChooser>();
    Result.GetMutable<FAssetChooser>().Asset = Asset;
    Table->DisabledRows.Add(false);
}

void AddNestedResult(UChooserTable* Table, UChooserTable* Nested)
{
    auto& Result = Table->ResultsStructs.AddDefaulted_GetRef();
    Result.InitializeAs<FNestedChooser>();
    Result.GetMutable<FNestedChooser>().Chooser = Nested;
    Table->DisabledRows.Add(false);
}

void SetFallbackAsset(UChooserTable* Table, UObject* Asset)
{
    Table->FallbackResult.InitializeAs<FAssetChooser>();
    Table->FallbackResult.GetMutable<FAssetChooser>().Asset = Asset;
}

void ResetTable(UChooserTable* Table, UChooserTable* Root)
{
    Table->OutputObjectType = ULadderActionAsset::StaticClass();
    Table->ResultType = EObjectChooserResultType::ObjectResult;
    Table->Version = UChooserTable::CurrentVersion;
    Table->RootChooser = Root;
    Table->ResultsStructs.Reset();
    Table->DisabledRows.Reset();
    Table->ColumnsStructs.Reset();
    Table->FallbackResult.Reset();
    Table->NestedChoosers.Reset();
    Table->NestedObjects.Reset();
}

UChooserTable* MakeNestedTable(UChooserTable* Root, const TCHAR* Name)
{
    if (UObject* Existing = StaticFindObjectFast(nullptr, Root, FName(Name)))
    {
        Existing->ClearFlags(RF_Public | RF_Standalone | RF_Transactional);
        Existing->Rename(nullptr, GetTransientPackage(), REN_DontCreateRedirectors | REN_NonTransactional);
        Existing->MarkAsGarbage();
    }
    auto* Sub = NewObject<UChooserTable>(Root, FName(Name), RF_Transactional);
    ResetTable(Sub, Root);
    Root->AddNestedChooser(Sub);
    return Sub;
}

bool BuildChooser(UChooserTable* Table, const TMap<FName, ULadderActionAsset*>& Actions)
{
    // Clear any previously embedded sub-choosers cleanly before rebuilding.
    TArray<UObject*> PriorNested;
    GetObjectsWithOuter(Table, PriorNested, EGetObjectsFlags::IncludeNestedObjects);
    for (UObject* Obj : PriorNested)
    {
        if (Obj && Obj->IsA<UChooserTable>())
        {
            Obj->ClearFlags(RF_Public | RF_Standalone | RF_Transactional);
            Obj->Rename(nullptr, GetTransientPackage(), REN_DontCreateRedirectors | REN_NonTransactional);
            Obj->MarkAsGarbage();
        }
    }

    ResetTable(Table, nullptr);
    Table->ContextData = {FInstancedStruct::Make<FContextObjectTypeStruct>()};
    auto& Context = Table->ContextData[0].GetMutable<FContextObjectTypeStruct>();
    Context.Struct = FLadderChooserContext::StaticStruct();
    Context.Direction = EContextObjectDirection::Read;

    // 1. Entry -> Entry_Top / Entry_Bottom -> Entry_BottomBack_Left / Entry_BottomBack_Right
    UChooserTable* Entry = MakeNestedTable(Table, TEXT("Entry"));
    UChooserTable* EntryTop = MakeNestedTable(Table, TEXT("Entry_Top"));
    UChooserTable* EntryBottom = MakeNestedTable(Table, TEXT("Entry_Bottom"));
    UChooserTable* EntryBackLeft = MakeNestedTable(Table, TEXT("Entry_BottomBack_Left"));
    UChooserTable* EntryBackRight = MakeNestedTable(Table, TEXT("Entry_BottomBack_Right"));
    UChooserTable* Loop = MakeNestedTable(Table, TEXT("Loop"));
    UChooserTable* Exit = MakeNestedTable(Table, TEXT("Exit"));

    // Root: [QueryPhase] -> Entry / Loop / Exit
    {
        auto& Query = AddColumn<FEnumColumn, FEnumContextProperty>(Table, GET_MEMBER_NAME_CHECKED(FLadderChooserContext, QueryPhase));
        const UEnum* Enum = StaticEnum<Phase>();
        Query.InputValue.GetMutable<FEnumContextProperty>().Binding.Enum = Enum;
        auto AddPhaseRow = [&](Phase P, UChooserTable* Target)
        {
            auto& Value = Query.RowValues.AddDefaulted_GetRef();
            Value.Value = static_cast<uint8>(P);
            Value.ValueName = Enum->GetNameByValue(Value.Value);
            AddNestedResult(Table, Target);
        };
        AddPhaseRow(Phase::Entry, Entry);
        AddPhaseRow(Phase::Loop, Loop);
        AddPhaseRow(Phase::Exit, Exit);
    }

    // Entry: [bDescending] -> Entry_Top / Entry_Bottom
    {
        auto& Down = AddColumn<FBoolColumn, FBoolContextProperty>(Entry, GET_MEMBER_NAME_CHECKED(FLadderChooserContext, bDescending));
        Down.RowValuesWithAny.Add(Yes); AddNestedResult(Entry, EntryTop);
        Down.RowValuesWithAny.Add(No);  AddNestedResult(Entry, EntryBottom);
    }

    // Entry_Top: [bAlternateVariant] -> Start_Top_02 / Start_Top
    {
        auto& Alt = AddColumn<FBoolColumn, FBoolContextProperty>(EntryTop, GET_MEMBER_NAME_CHECKED(FLadderChooserContext, bAlternateVariant));
        Alt.RowValuesWithAny.Add(Yes); AddAssetResult(EntryTop, Actions.FindChecked(TEXT("Start_Top_02")));
        Alt.RowValuesWithAny.Add(No);  AddAssetResult(EntryTop, Actions.FindChecked(TEXT("Start_Top")));
    }

    // Entry_Bottom: [ApproachX, ApproachY] -> Front / Back_Left / Back_Right
    {
        auto& X = AddColumn<FFloatRangeColumn, FFloatContextProperty>(EntryBottom, GET_MEMBER_NAME_CHECKED(FLadderChooserContext, ApproachX));
        auto& Y = AddColumn<FFloatRangeColumn, FFloatContextProperty>(EntryBottom, GET_MEMBER_NAME_CHECKED(FLadderChooserContext, ApproachY));
        AddRangeCell(X, Front);    AddRangeCell(Y, All);      AddAssetResult(EntryBottom, Actions.FindChecked(TEXT("Start_BottomFront")));
        AddRangeCell(X, Positive); AddRangeCell(Y, Positive); AddNestedResult(EntryBottom, EntryBackLeft);
        AddRangeCell(X, Positive); AddRangeCell(Y, Front);    AddNestedResult(EntryBottom, EntryBackRight);
    }

    // Entry_BottomBack_Left & Right: [ApproachX, Speed2D] -> 2 run rules + Fallback idle
    auto BuildBackBranch = [&](UChooserTable* Sub, FName RunId, FName IdleId)
    {
        auto& X = AddColumn<FFloatRangeColumn, FFloatContextProperty>(Sub, GET_MEMBER_NAME_CHECKED(FLadderChooserContext, ApproachX));
        auto& Speed = AddColumn<FFloatRangeColumn, FFloatContextProperty>(Sub, GET_MEMBER_NAME_CHECKED(FLadderChooserContext, Speed2D));
        AddRangeCell(X, RunX); AddRangeCell(Speed, All);      AddAssetResult(Sub, Actions.FindChecked(RunId));
        AddRangeCell(X, All);  AddRangeCell(Speed, RunSpeed); AddAssetResult(Sub, Actions.FindChecked(RunId));
        SetFallbackAsset(Sub, Actions.FindChecked(IdleId));
    };
    BuildBackBranch(EntryBackLeft, TEXT("Start_BottomBack_Left_Run"), TEXT("Start_BottomBack_Left"));
    BuildBackBranch(EntryBackRight, TEXT("Start_BottomBack_Right_Run"), TEXT("Start_BottomBack_Right"));

    // Loop: [bDescending] -> Loop_Up_1 / Loop_Down_1
    {
        auto& Down = AddColumn<FBoolColumn, FBoolContextProperty>(Loop, GET_MEMBER_NAME_CHECKED(FLadderChooserContext, bDescending));
        Down.RowValuesWithAny.Add(No);  AddAssetResult(Loop, Actions.FindChecked(TEXT("Loop_Up_1")));
        Down.RowValuesWithAny.Add(Yes); AddAssetResult(Loop, Actions.FindChecked(TEXT("Loop_Down_1")));
    }

    // Exit: [bDescending] -> End_Up_1 / End_Down_1
    {
        auto& Down = AddColumn<FBoolColumn, FBoolContextProperty>(Exit, GET_MEMBER_NAME_CHECKED(FLadderChooserContext, bDescending));
        Down.RowValuesWithAny.Add(No);  AddAssetResult(Exit, Actions.FindChecked(TEXT("End_Up_1")));
        Down.RowValuesWithAny.Add(Yes); AddAssetResult(Exit, Actions.FindChecked(TEXT("End_Down_1")));
    }

    for (UChooserTable* Sub : {EntryBackLeft, EntryBackRight, EntryTop, EntryBottom, Entry, Loop, Exit, Table})
        Sub->Compile(true);
    Table->PostLoad();
    for (UChooserTable* Sub : {EntryBackLeft, EntryBackRight, EntryTop, EntryBottom, Entry, Loop, Exit, Table})
        Sub->Compile(true);

    FDataValidationContext Validation;
    if (Table->IsDataValid(Validation) == EDataValidationResult::Invalid)
    {
        UE_LOG(LogTemp, Error, TEXT("Invalid chooser %s"), *Table->GetPathName());
        return false;
    }
    for (const auto& Probe : SoulLadder::ChooserScenarios)
    {
        const auto* Action = ULadderActionAsset::Choose(Table, Probe.Context());
        if (Action != Actions.FindChecked(Probe.Expected))
        {
            UE_LOG(LogTemp, Error, TEXT("Chooser expected %s, got %s"), Probe.Expected, *GetNameSafe(Action));
            return false;
        }
    }
    return true;
}

bool AuthorRailCurve(UAnimSequence* Clip)
{
    const float End = Clip->GetPlayLength();
    if (End <= 1.66f || !Clip->GetDataModel()) return false;
    IAnimationDataController& Controller = Clip->GetController();
    IAnimationDataController::FScopedBracket Edit(Controller, FText::FromString(TEXT("Author ladder side rail curve")), false);
    const FAnimationCurveIdentifier Id(TEXT("IK_SideRail_R"), ERawCurveTrackTypes::RCT_Float);
    if (!Clip->GetDataModel()->FindFloatCurve(Id) && !Controller.AddCurve(Id, AACF_DefaultCurve, false)) return false;
    TArray<FRichCurveKey> Keys;
    for (float Time : {0.f, 1.45f, 1.66f, End})
    {
        FRichCurveKey& Key = Keys.Emplace_GetRef(Time, Time >= 1.66f ? 1.f : 0.f);
        Key.InterpMode = RCIM_Cubic;
        Key.TangentMode = RCTM_User;
        Key.ArriveTangent = Key.LeaveTangent = 0.f;
    }
    return Controller.SetCurveKeys(Id, Keys, false);
}

template<class T>
T* AddWindow(UAnimSequence* Clip, float Start, float End)
{
    T* State = NewObject<T>(Clip, NAME_None, RF_Transactional);
    auto& Event = Clip->Notifies.AddDefaulted_GetRef();
    Event.NotifyStateClass = State;
    Event.NotifyName = FName(*State->GetNotifyName());
    Event.Guid = FGuid::NewGuid();
    Event.TrackIndex = 0;
    Event.Link(Clip, Start);
    Event.EndLink.Link(Clip, End);
    Event.SetDuration(End - Start);
    return State;
}

bool AuthorLeapWindows(UAnimSequence* Clip)
{
    if (Clip->GetPlayLength() < 1.25f) return false;
    if (Clip->AnimNotifyTracks.IsEmpty()) Clip->InitializeNotifyTrack();
    Clip->Notifies.RemoveAll([](const FAnimNotifyEvent& Event)
    {
        return Cast<UAnimNotifyState_LadderLeapWarp>(Event.NotifyStateClass) ||
               Cast<UAnimNotifyState_LadderAllowReverse>(Event.NotifyStateClass);
    });
    auto* Mid = AddWindow<UAnimNotifyState_LadderLeapWarp>(Clip, .13f, .43f);
    Mid->HandSide = 1;
    Mid->CatchSampleTime = .60f;
    Mid->EntryCutoffTime = .50f;
    Mid->bUseMidPalmOffset = true;
    auto* Last = AddWindow<UAnimNotifyState_LadderLeapWarp>(Clip, .79f, 1.13f);
    Last->HandSide = 0;
    Last->CatchSampleTime = 1.25f;
    Last->EntryCutoffTime = 1.15f;
    Last->bUseMidPalmOffset = false;
    Last->HintSwitchTime = .50f;
    Last->LatchTime = .90f;
    AddWindow<UAnimNotifyState_LadderAllowReverse>(Clip, 0.f, .085f);
    AddWindow<UAnimNotifyState_LadderAllowReverse>(Clip, .55f, .72f)->TriggerTime = .58f;
    AddWindow<UAnimNotifyState_LadderAllowReverse>(Clip, 1.21f, Clip->GetPlayLength())->TriggerTime = 1.24f;
    Clip->SortNotifies();
    Clip->AuthoredSyncMarkers.RemoveAll([](const FAnimSyncMarker& M) { return M.MarkerName == TEXT("Ladder_BrakeCatch"); });
    auto& Marker = Clip->AuthoredSyncMarkers.AddDefaulted_GetRef();
    Marker.MarkerName = TEXT("Ladder_BrakeCatch");
    Marker.Time = .60f;
    Marker.TrackIndex = 0;
    Marker.Guid = FGuid::NewGuid();
    Clip->SortSyncMarkers();
    Clip->RefreshSyncMarkerDataFromAuthored();
    Clip->RefreshCacheData();
    return true;
}
}

int32 USoulLadderMigrateCommandlet::Main(const FString& Params)
{
    using namespace SoulLadderMigration;
    UWorld* World = LoadAsset<UWorld>(TEXT("/Game/SoulLadder/Lvl_SoulLadder"));
    UBlueprint* Blueprint = LoadAsset<UBlueprint>(TEXT("/Game/SoulLadder/Blueprints/BP_SoulLadder"));
    ASoulLadder* Defaults = Blueprint && Blueprint->GeneratedClass ?
        Cast<ASoulLadder>(Blueprint->GeneratedClass->GetDefaultObject()) : nullptr;
    ASoulLadder* Ladder = nullptr;
    if (World && World->PersistentLevel && Defaults)
    {
        for (AActor* Actor : World->PersistentLevel->Actors)
        {
            if (Actor && Actor->IsA(Blueprint->GeneratedClass))
            {
                if (Ladder)
                {
                    UE_LOG(LogTemp, Error, TEXT("Multiple placed BP_SoulLadder actors in %s"), *World->GetPathName());
                    return 1;
                }
                Ladder = CastChecked<ASoulLadder>(Actor);
            }
        }
    }
    if (!Ladder)
    {
        UE_LOG(LogTemp, Error, TEXT("Missing ladder Blueprint, generated class, or placed actor in Lvl_SoulLadder"));
        return 1;
    }

    const bool Legacy = !Ladder->Timelines.IsEmpty();
    if ((Legacy && Ladder->Timelines.Num() != 11) || (!Legacy && !Ladder->MannyClips.IsEmpty()))
    {
        UE_LOG(LogTemp, Error, TEXT("Incomplete legacy maps on %s"), *Ladder->GetPathName());
        return 1;
    }

    const FString Animations = TEXT("/Game/SoulLadder/Animations/");
    const FString MannyPrefix = Animations + TEXT("Manny/Manny_Hun_Ladder_");
    const UAnimSequence* MannyGrip = LoadAsset<UAnimSequence>(MannyPrefix + TEXT("Up_L"));
    UClass* MannyGraphClass = LoadClass<USoulLadderAnimation>(nullptr,
        TEXT("/Game/SoulLadder/Character/ABP_LadderManny.ABP_LadderManny_C"));
    if (!MannyGrip || !MannyGrip->GetSkeleton() || !MannyGraphClass)
    {
        UE_LOG(LogTemp, Error, TEXT("Unable to load Manny's ladder graph or grip skeleton"));
        return 1;
    }

    TMap<FName, ULadderActionAsset*> Actions;
    TArray<UObject*> ToSave;
    for (const FActionSpec& Spec : ActionSpecs)
    {
        const FString Id = Spec.Id.ToString();
        const FString ActionPath = DataRoot + TEXT("Actions/DA_Ladder_") + Id;
        auto* Action = Legacy ? EditAsset<ULadderActionAsset>(ActionPath) : LoadAsset<ULadderActionAsset>(ActionPath);
        if (!Action || (!Legacy && Action->ActionId != Spec.Id))
        {
            UE_LOG(LogTemp, Error, TEXT("Missing or mismatched action %s"), *ActionPath);
            return 1;
        }
        if (Legacy)
        {
            const FLadderTimeline* Track = Ladder->Timelines.Find(Spec.Id);
            if (!Track)
            {
                UE_LOG(LogTemp, Error, TEXT("Missing legacy timeline for %s"), *Id);
                return 1;
            }
            Action->Timeline = *Track;
            Action->Clip = Ladder->MannyClips.FindRef(Track->Clip);
        }
        const FLadderTimeline& Track = Action->Timeline;
        if (!Track.Source || Track.Duration <= 0.f || Track.Clip.IsNone())
        {
            UE_LOG(LogTemp, Error, TEXT("Invalid timeline for %s"), *Id);
            return 1;
        }
        const FString ClipPath = MannyPrefix + Track.Clip.ToString();
        // Actions from the first migration already hold the timeline but lack a direct clip.
        if (!Legacy && !Action->Clip) Action->Clip = LoadAsset<UAnimSequence>(ClipPath);
        if (!Action->Clip || Action->Clip->GetPackage()->GetName() != ClipPath ||
            Action->Clip->GetSkeleton() != MannyGrip->GetSkeleton())
        {
            UE_LOG(LogTemp, Error, TEXT("Expected Manny clip %s for %s"), *ClipPath, *Id);
            return 1;
        }
        Action->ActionId = Spec.Id;
        Action->Band = Spec.Band;
        Action->Role = Spec.Role;
        Actions.Add(Spec.Id, Action);
        ToSave.Add(Action);
    }

    TSet<UAnimSequence*> RailClips;
    for (const auto& Pair : Actions)
    {
        const ULadderActionAsset* Action = Pair.Value;
        if (Action->Role != ELadderActionRole::TopEntry) continue;
        const FLadderTimeline& Track = Action->Timeline;
        const FString ClipId = Track.Clip.ToString();
        if ((ClipId != TEXT("StartClimb_2") && ClipId != TEXT("StartClimb_2_Top")) ||
            Track.Source->GetPackage()->GetName() != Animations + TEXT("Hun_Ladder_") + ClipId)
        {
            UE_LOG(LogTemp, Error, TEXT("Unexpected top-entry source for %s"), *Action->GetPathName());
            return 1;
        }
        RailClips.Add(Track.Source);
        RailClips.Add(Action->Clip);
    }
    UAnimSequence* Up = Actions.FindChecked(TEXT("Loop_Up_1"))->Timeline.Source;
    if (RailClips.Num() != 4 || Up->GetPackage()->GetName() != Animations + TEXT("Hun_Ladder_Up_Fast_2"))
    {
        UE_LOG(LogTemp, Error, TEXT("Expected four distinct top-entry sequences and Hun_Ladder_Up_Fast_2"));
        return 1;
    }
    for (auto* Clip : RailClips)
    {
        if (!AuthorRailCurve(Clip))
        {
            UE_LOG(LogTemp, Error, TEXT("Failed to author IK_SideRail_R on %s"), *Clip->GetPathName());
            return 1;
        }
        ToSave.Add(Clip);
    }
    if (!AuthorLeapWindows(Up))
    {
        UE_LOG(LogTemp, Error, TEXT("Up loop too short for authored windows: %s"), *Up->GetPathName());
        return 1;
    }
    ToSave.Add(Up);
    UChooserTable* Chooser = EditAsset<UChooserTable>(DataRoot + TEXT("CHT_SoulLadder"));
    if (!Chooser || !BuildChooser(Chooser, Actions)) return 1;
    ToSave.Add(Chooser);

    FAssetCompilingManager::Get().FinishAllCompilation();
    for (auto* Asset : ToSave)
        if (!SaveAsset(Asset)) return 1;

    Defaults->PhaseChooser = Chooser;
    Defaults->LadderAnimGraph = MannyGraphClass;
    if (!SaveAsset(Blueprint)) return 1;
    Ladder->PhaseChooser = Chooser;
    Ladder->LadderAnimGraph = MannyGraphClass;
    Ladder->Timelines.Reset();
    Ladder->MannyClips.Reset();

    // Remove holo character switch stands/manager and any YuYao actors from Lvl_SoulLadder.
    TArray<AActor*> ActorsToRemove;
    for (AActor* Actor : World->PersistentLevel->Actors)
    {
        if (!Actor) continue;
        const FString Name = Actor->GetName();
        const FString ClassName = Actor->GetClass()->GetName();
        if (Actor->IsA<AHoloCharacterStand>() || Actor->IsA<AHoloCharacterSwitchManager>() ||
            Name.Contains(TEXT("YuYao")) || ClassName.Contains(TEXT("YuYao")))
        {
            ActorsToRemove.Add(Actor);
        }
    }
    if (!ActorsToRemove.IsEmpty())
    {
        World->PersistentLevel->Modify();
        for (AActor* Actor : ActorsToRemove)
        {
            UE_LOG(LogTemp, Display, TEXT("Removing actor from Lvl_SoulLadder: %s (%s)"), *Actor->GetName(), *Actor->GetClass()->GetName());
            World->PersistentLevel->Actors.Remove(Actor);
            World->PersistentLevel->ActorsForGC.Remove(Actor);
            TArray<UObject*> Subobjects;
            GetObjectsWithOuter(Actor, Subobjects, EGetObjectsFlags::IncludeNestedObjects);
            for (UObject* Sub : Subobjects)
            {
                if (!Sub) continue;
                Sub->ClearFlags(RF_Public | RF_Standalone | RF_Transactional);
                Sub->MarkAsGarbage();
            }
            Actor->ClearFlags(RF_Public | RF_Standalone | RF_Transactional);
            Actor->Rename(nullptr, GetTransientPackage(), REN_DontCreateRedirectors | REN_NonTransactional);
            Actor->MarkAsGarbage();
        }
        TArray<UObject*> OrphanLevelObjects;
        GetObjectsWithOuter(World->PersistentLevel, OrphanLevelObjects, EGetObjectsFlags::None);
        for (UObject* Obj : OrphanLevelObjects)
        {
            if (!Obj) continue;
            const FString ObjName = Obj->GetName();
            if (ObjName.Contains(TEXT("Holo")) || ObjName.Contains(TEXT("YuYao")))
            {
                Obj->ClearFlags(RF_Public | RF_Standalone | RF_Transactional);
                Obj->Rename(nullptr, GetTransientPackage(), REN_DontCreateRedirectors | REN_NonTransactional);
                Obj->MarkAsGarbage();
            }
        }
        CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
    }

    if (Ladder->IsPackageExternal() && !SaveAsset(Ladder)) return 1;
    if (!SaveAsset(World)) return 1;
    UE_LOG(LogTemp, Display, TEXT("Saved 11 Manny ladder actions, chooser, animations, Blueprint and level (removed %d holo/YuYao actors)."), ActorsToRemove.Num());
    return 0;
}
#endif
