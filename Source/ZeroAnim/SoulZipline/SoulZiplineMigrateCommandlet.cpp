#include "SoulZiplineMigrateCommandlet.h"

#if WITH_EDITOR
#include "SoulZipline.h"
#include "SoulZiplineAnimNotifies.h"
#include "SoulZiplineChooserScenarios.h"
#include "../HoloCharacterStand.h"
#include "../HoloCharacterSwitchManager.h"
#include "Animation/AnimData/IAnimationDataController.h"
#include "Animation/AnimSequence.h"
#include "Components/ActorComponent.h"
#include "AssetCompilingManager.h"
#include "AssetRegistry/AssetRegistryModule.h"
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

namespace SoulZiplineMigration
{
using Phase = EZiplineQueryPhase;
const FString DataRoot = TEXT("/Game/SoulZipline/Data/");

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

void ResetTable(UChooserTable* Table, UChooserTable* Root)
{
    Table->OutputObjectType = UZiplineActionAsset::StaticClass();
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

bool BuildChooser(UChooserTable* Table, const TMap<FName, UZiplineActionAsset*>& Actions)
{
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
    Context.Struct = FZiplineChooserContext::StaticStruct();
    Context.Direction = EContextObjectDirection::Read;

    // Nested Entry sub-chooser: [EntryYawDelta] -> Mount / TurnLeft / TurnRight
    auto* Entry = NewObject<UChooserTable>(Table, TEXT("Entry"), RF_Transactional);
    ResetTable(Entry, Table);
    Table->AddNestedChooser(Entry);
    {
        auto& Yaw = AddColumn<FFloatRangeColumn, FFloatContextProperty>(Entry, GET_MEMBER_NAME_CHECKED(FZiplineChooserContext, EntryYawDelta));
        auto AddYawRow = [&](TOptional<float> MinYaw, TOptional<float> MaxYaw, FName Id)
        {
            auto& Range = Yaw.RowValues.AddDefaulted_GetRef();
            Range.bNoMin = !MinYaw.IsSet();
            Range.bNoMax = !MaxYaw.IsSet();
            Range.Min = MinYaw.Get(0.f);
            Range.Max = MaxYaw.Get(0.f);
            AddAssetResult(Entry, Actions.FindChecked(Id));
        };
        AddYawRow(-44.99f, 44.99f, TEXT("Mount"));
        AddYawRow({}, 0.f, TEXT("TurnLeft"));
        AddYawRow(0.f, {}, TEXT("TurnRight"));
    }

    // Root: [QueryPhase] -> Entry (nested) / Mount / Ride / Dismount
    {
        auto& Query = AddColumn<FEnumColumn, FEnumContextProperty>(Table, GET_MEMBER_NAME_CHECKED(FZiplineChooserContext, QueryPhase));
        const UEnum* Enum = StaticEnum<Phase>();
        Query.InputValue.GetMutable<FEnumContextProperty>().Binding.Enum = Enum;
        auto AddPhase = [&](Phase P)
        {
            auto& Value = Query.RowValues.AddDefaulted_GetRef();
            Value.Value = static_cast<uint8>(P);
            Value.ValueName = Enum->GetNameByValue(Value.Value);
        };
        AddPhase(Phase::Entry);    AddNestedResult(Table, Entry);
        AddPhase(Phase::Mount);    AddAssetResult(Table, Actions.FindChecked(TEXT("Mount")));
        AddPhase(Phase::Ride);     AddAssetResult(Table, Actions.FindChecked(TEXT("Ride")));
        AddPhase(Phase::Dismount); AddAssetResult(Table, Actions.FindChecked(TEXT("Dismount")));
    }

    Entry->Compile(true);
    Table->Compile(true);
    Table->PostLoad();
    Entry->Compile(true);
    Table->Compile(true);

    FDataValidationContext Validation;
    if (Table->IsDataValid(Validation) == EDataValidationResult::Invalid)
    {
        UE_LOG(LogTemp, Error, TEXT("Invalid chooser %s"), *Table->GetPathName());
        return false;
    }
    for (const auto& Probe : SoulZipline::ChooserScenarios)
    {
        const auto* Action = UZiplineActionAsset::Choose(Table, Probe.Context());
        if (Action != Actions.FindChecked(Probe.Expected))
        {
            UE_LOG(LogTemp, Error, TEXT("Chooser expected %s, got %s"), Probe.Expected, *GetNameSafe(Action));
            return false;
        }
    }
    return true;
}

using Kind = EZiplineEventKind;

struct FPointEvent
{
    float Time;
    Kind Type;
    FName Name = NAME_None;
    bool bCancel = false;
};

struct FActionSpec
{
    FName Id;
    ESoulClip ClipId;
    const TCHAR* Sequence;
    float Duration, Blend;
    TArray<FRichCurveKey> RateKeys, GripKeys;
    TOptional<TPair<float, float>> Warp;
    TArray<FPointEvent> Events;
};

// GripKeys ends at the last change in grip. Each sequence supplies its own final hold key.
const FActionSpec Specs[] = {
    {TEXT("TurnLeft"), ESoulClip::TurnLeft, TEXT("Hun_GASP_Run_Reface_Start_F_L_090_SpecialMoveTest"),
        .6f, .20f, {{0.f, 1.f}}, {}, {}, {{.06942533f, Kind::Cue, TEXT("Walk_cloth_movement")}}},
    {TEXT("TurnRight"), ESoulClip::TurnRight, TEXT("Hun_GASP_Run_Reface_Start_F_R_090_SpecialMoveTest"),
        .6f, .20f, {{0.f, 1.f}}, {}, {}, {{.08932704f, Kind::Cue, TEXT("Walk_cloth_movement")}}},
    {TEXT("Mount"), ESoulClip::Mount, TEXT("Hun_RopeSliding_Start"), 1.6666666f, .20f,
        {{0.f, 1.f}, {.2796726f, 1.f}, {.51360387f, 1.15f}, {1.6666666f, 1.15f}},
        {{0.f, 0.f}, {.81f, 0.f}, {1.097084f, 1.f}}, TPair<float, float>(.40604663f, 1.097084f),
        {{.07162204f, Kind::Cue, TEXT("Roll_CartWheel_Single")}, {.175637f, Kind::MountFeedback},
         {.8334647f, Kind::Cue, TEXT("Rope_Touch_S_03")}}},
    {TEXT("Ride"), ESoulClip::Ride, TEXT("Hun_RopeSliding_Loop"), 5.6666665f, .50f,
        {{0.f, 1.4f}}, {{0.f, 1.f}}, {},
        {{.048745763f, Kind::CueLoop, TEXT("Rope_Rub_L_02")}, {5.597508f, Kind::FadeOutFriction}}},
    {TEXT("Dismount"), ESoulClip::Dismount, TEXT("Hun_RopeSliding_End"), 2.35f, .25f,
        {{0.f, 1.f}, {.3f, 1.f}, {.6f, 1.1f}, {1.5f, 1.f}, {2.35f, 1.f}},
        {{0.f, 1.f}, {.025f, 1.f}, {.16f, 0.f}}, TPair<float, float>(.10207611f, .80761003f),
        {{.072908f, Kind::Cue, TEXT("Common_Leg")}, {.074444f, Kind::Cue, TEXT("Jump_Ladder_Light")},
         {.090709f, Kind::Cue, TEXT("Roll_LeftRight")}, {.153589f, Kind::Cue, TEXT("Sword_PickUp_M_02")},
         {.4072963f, Kind::Marker, TEXT("GameplayEvent.SpecialMove.Interact.EndInteract")},
         {.49829566f, Kind::RestoreCollision}, {.6888256f, Kind::EnterFalling},
         {.7393864f, Kind::Cue, TEXT("Land_Heavy")}, {.7571428f, Kind::Marker, TEXT("CharacterState.SpecialMove.Interrupt.Combo")},
         {.97021943f, Kind::Marker, TEXT("CharacterState.SpecialMove.Interrupt.Cancel"), true}}}
};

void SetSmoothTangents(TArray<FRichCurveKey>& Keys)
{
    for (FRichCurveKey& Key : Keys)
    {
        Key.InterpMode = RCIM_Cubic;
        Key.TangentMode = RCTM_User;
        Key.ArriveTangent = Key.LeaveTangent = 0.f;
    }
}

bool AuthorGrip(UAnimSequence* Clip, TArray<FRichCurveKey> Keys)
{
    const float End = Clip->GetPlayLength();
    if (!Clip->GetDataModel() || End <= Keys.Last().Time) return false;
    const float Hold = Keys.Last().Value;
    Keys.Emplace(End, Hold);
    SetSmoothTangents(Keys);
    IAnimationDataController& Controller = Clip->GetController();
    IAnimationDataController::FScopedBracket Edit(Controller, FText::FromString(TEXT("Author zipline grip")), false);
    const FAnimationCurveIdentifier Id(TEXT("IK_ZiplineGrip"), ERawCurveTrackTypes::RCT_Float);
    if (!Clip->GetDataModel()->FindFloatCurve(Id) && !Controller.AddCurve(Id, AACF_DefaultCurve, false)) return false;
    return Controller.SetCurveKeys(Id, Keys, false);
}

void AuthorNotifies(UAnimSequence* Source, const FActionSpec& Spec)
{
    if (Source->AnimNotifyTracks.IsEmpty()) Source->InitializeNotifyTrack();
    TArray<FAnimNotifyEvent> Previous;
    Source->Notifies.RemoveAll([&Previous](const FAnimNotifyEvent& Event)
    {
        if (!Cast<UAnimNotify_ZiplineEvent>(Event.Notify) && !Cast<UAnimNotifyState_ZiplineWarp>(Event.NotifyStateClass))
            return false;
        Previous.Add(Event);
        return true;
    });

    // Preserve notify object identities and editor GUIDs when re-authoring an existing track.
    auto AddEvent = [&](float Time, bool bState) -> FAnimNotifyEvent&
    {
        const auto* Existing = Previous.FindByPredicate([=](const FAnimNotifyEvent& Event)
        {
            return Event.GetTime() == Time && (Event.NotifyStateClass != nullptr) == bState;
        });
        auto& Event = Source->Notifies.AddDefaulted_GetRef();
        if (Existing)
        {
            Event.Notify = Existing->Notify;
            Event.NotifyStateClass = Existing->NotifyStateClass;
            Event.Guid = Existing->Guid;
        }
        else
        {
            Event.Guid = FGuid::NewGuid();
        }
        Event.TrackIndex = 0;
        Event.Link(Source, Time);
        return Event;
    };
    if (Spec.Warp.IsSet())
    {
        const auto& Window = Spec.Warp.GetValue();
        auto& Event = AddEvent(Window.Key, true);
        if (!Event.NotifyStateClass)
            Event.NotifyStateClass = NewObject<UAnimNotifyState_ZiplineWarp>(Source, NAME_None, RF_Transactional);
        Event.NotifyName = FName(*Event.NotifyStateClass->GetNotifyName());
        Event.EndLink.Link(Source, Window.Value);
        Event.SetDuration(Window.Value - Window.Key);
    }
    for (const auto& Point : Spec.Events)
    {
        auto& Event = AddEvent(Point.Time, false);
        if (!Event.Notify)
            Event.Notify = NewObject<UAnimNotify_ZiplineEvent>(Source, NAME_None, RF_Transactional);
        auto* Notify = CastChecked<UAnimNotify_ZiplineEvent>(Event.Notify);
        Notify->Kind = Point.Type;
        Notify->EventName = Point.Name;
        Notify->FadeOutDuration = GetDefault<UAnimNotify_ZiplineEvent>()->FadeOutDuration;
        Notify->bEnableCancelWindow = Point.bCancel;
        Event.NotifyName = FName(*Notify->GetNotifyName());
    }
    Source->SortNotifies();
    Source->RefreshCacheData();
}

bool IsLegacyObject(const UObject* Object)
{
    const auto Matches = [](const FString& Name) { return Name.Contains(TEXT("Holo")) || Name.Contains(TEXT("YuYao")); };
    return Object->IsA<AHoloCharacterStand>() || Object->IsA<AHoloCharacterSwitchManager>() ||
        Matches(Object->GetName()) || Matches(Object->GetClass()->GetName());
}

void RemoveLevelObject(ULevel* Level, UObject* Object)
{
    if (AActor* Actor = Cast<AActor>(Object))
    {
        Level->Actors.Remove(Actor);
        Level->ActorsForGC.Remove(Actor);
    }
    else if (auto* Component = Cast<UActorComponent>(Object))
    {
        Component->DestroyComponent();
    }
    TArray<UObject*> Children;
    GetObjectsWithOuter(Object, Children, EGetObjectsFlags::IncludeNestedObjects);
    for (UObject* Child : Children)
    {
        Child->ClearFlags(RF_Public | RF_Standalone | RF_Transactional);
        Child->MarkAsGarbage();
    }
    Object->ClearFlags(RF_Public | RF_Standalone | RF_Transactional);
    Object->Rename(nullptr, GetTransientPackage(), REN_DontCreateRedirectors | REN_NonTransactional);
    Object->MarkAsGarbage();
}

void CleanLevel(ULevel* Level)
{
    Level->Modify();
    TArray<UObject*> Objects;
    GetObjectsWithOuter(Level, Objects, EGetObjectsFlags::IncludeNestedObjects);
    TSet<UObject*> Legacy;
    for (UObject* Object : Objects)
    {
        if (IsLegacyObject(Object)) Legacy.Add(Object);
    }
    // Remove a matching subtree once, including components of retained actors.
    for (UObject* Object : Legacy)
    {
        bool bCovered = false;
        for (UObject* Outer = Object->GetOuter(); Outer && Outer != Level; Outer = Outer->GetOuter())
        {
            if (Legacy.Contains(Outer)) { bCovered = true; break; }
        }
        if (!bCovered) RemoveLevelObject(Level, Object);
    }
    if (!Legacy.IsEmpty()) CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
}
}

int32 USoulZiplineMigrateCommandlet::Main(const FString& Params)
{
    using namespace SoulZiplineMigration;
    UWorld* World = LoadAsset<UWorld>(TEXT("/Game/SoulZipline/Lvl_SoulZipline"));
    UBlueprint* Blueprint = LoadAsset<UBlueprint>(TEXT("/Game/SoulZipline/Blueprints/BP_SoulZipline"));
    ASoulZipline* Defaults = Blueprint && Blueprint->GeneratedClass ?
        Cast<ASoulZipline>(Blueprint->GeneratedClass->GetDefaultObject()) : nullptr;
    ASoulZipline* Line = nullptr;
    if (World && World->PersistentLevel && Defaults)
    {
        for (AActor* Actor : World->PersistentLevel->Actors)
        {
            if (!Actor || !Actor->IsA(Blueprint->GeneratedClass)) continue;
            if (Line)
            {
                UE_LOG(LogTemp, Error, TEXT("Multiple placed BP_SoulZipline actors"));
                return 1;
            }
            Line = CastChecked<ASoulZipline>(Actor);
        }
    }
    if (!Line)
    {
        UE_LOG(LogTemp, Error, TEXT("Missing zipline Blueprint, generated class, or placed actor in Lvl_SoulZipline"));
        return 1;
    }

    TMap<FName, UZiplineActionAsset*> Actions;
    TArray<UObject*> ToSave;
    const FString Animations = TEXT("/Game/SoulZipline/Animations/");
    for (const FActionSpec& Spec : Specs)
    {
        auto* Source = LoadAsset<UAnimSequence>(Animations + Spec.Sequence);
        auto* Clip = LoadAsset<UAnimSequence>(Animations + TEXT("Manny/Manny_") + Spec.Sequence);
        auto* Action = EditAsset<UZiplineActionAsset>(DataRoot + TEXT("Actions/DA_Zipline_") + Spec.Id.ToString());
        if (!Action || !Source || !Clip)
        {
            UE_LOG(LogTemp, Error, TEXT("Missing action or sequence for %s"), *Spec.Id.ToString());
            return 1;
        }
        Action->ActionId = Spec.Id;
        Action->Phase = Spec.ClipId;
        Action->Source = Source;
        Action->Clip = Clip;
        Action->Duration = Spec.Duration;
        Action->BlendIn = Spec.Blend;
        Action->bLooping = Spec.ClipId == ESoulClip::Ride;
        auto RateKeys = Spec.RateKeys;
        SetSmoothTangents(RateKeys);
        Action->Rate.ExternalCurve = nullptr;
        Action->Rate.GetRichCurve()->SetKeys(RateKeys);
        if (!Spec.GripKeys.IsEmpty())
        {
            if (!AuthorGrip(Source, Spec.GripKeys) || !AuthorGrip(Clip, Spec.GripKeys))
            {
                UE_LOG(LogTemp, Error, TEXT("Failed to author grip on %s or %s"), *Source->GetName(), *Clip->GetName());
                return 1;
            }
            ToSave.Add(Clip);
        }
        AuthorNotifies(Source, Spec);
        Actions.Add(Spec.Id, Action);
        ToSave.Add(Source);
        ToSave.Add(Action);
    }

    UChooserTable* Chooser = EditAsset<UChooserTable>(DataRoot + TEXT("CHT_SoulZipline"));
    if (!Chooser || !BuildChooser(Chooser, Actions)) return 1;
    ToSave.Add(Chooser);
    FAssetCompilingManager::Get().FinishAllCompilation();
    for (UObject* Asset : ToSave)
        if (!SaveAsset(Asset)) return 1;

    Defaults->PhaseChooser = Chooser;
    Line->PhaseChooser = Chooser;
    if (!SaveAsset(Blueprint)) return 1;
    CleanLevel(World->PersistentLevel);
    if (Line->IsPackageExternal() && !SaveAsset(Line)) return 1;
    if (!SaveAsset(World)) return 1;
    UE_LOG(LogTemp, Display, TEXT("Saved five Manny zipline actions, source events, grip curves, chooser, Blueprint and level."));
    return 0;
}
#endif
