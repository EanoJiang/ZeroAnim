#include "SoulZipline.h"
#include "SoulZiplineTrail.h"
#include "SoulZiplineAnimNotifies.h"
#include "Animation/AnimSequence.h"
#include "../PlumPoleInteractPromptWidget.h"
#include "Framework/Application/IInputProcessor.h"
#include "Framework/Application/SlateApplication.h"
#include "Engine/LocalPlayer.h"
#include "GameFramework/InputDeviceSubsystem.h"
#include "GameFramework/InputSettings.h"
#include "SoulZiplineCamera.h"
#include "Materials/MaterialInstanceDynamic.h"

#include "Components/AudioComponent.h"
#include "Components/InputComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/SplineComponent.h"
#include "Components/SplineMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/ForceFeedbackEffect.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerStart.h"
#include "Kismet/GameplayStatics.h"
#include "Sound/SoundBase.h"
#include "UObject/ConstructorHelpers.h"

namespace
{
const FName FeedbackTag(TEXT("SoulZipline"));

bool IsPlayable(const UZiplineActionAsset* Action)
{
    return Action && Action->Source && Action->Clip && Action->Duration > 0.f;
}
}

ASoulZiplineGameMode::ASoulZiplineGameMode()
{
    static ConstructorHelpers::FClassFinder<ACharacter> Manny(TEXT("/Game/SoulZipline/Character/BP_ZiplineManny"));
    static ConstructorHelpers::FClassFinder<APlayerController> PC(TEXT("/Game/ThirdPerson/Blueprints/BP_ThirdPersonPlayerController"));
    static ConstructorHelpers::FObjectFinder<USkeletalMesh> Mesh(TEXT("/Game/Characters/Mannequins/Meshes/SKM_Manny_Simple"));
    static ConstructorHelpers::FClassFinder<UAnimInstance> M(TEXT("/Game/SoulZipline/Character/ABP_ZiplineManny"));
    DefaultPawnClass=Manny.Class; MannyMesh=Mesh.Object;
    MannyGraph=M.Class; PlayerControllerClass=PC.Class; HUDClass=ASoulZiplineHUD::StaticClass();
}
void ASoulZiplineGameMode::InitGame(const FString& MapName,const FString& Options,FString& Error)
{
    Super::InitGame(MapName,Options,Error);
    GetWorld()->AddOnActorSpawnedHandler(FOnActorSpawned::FDelegate::CreateUObject(this,&ASoulZiplineGameMode::ConfigurePawn));
}
void ASoulZiplineGameMode::ConfigurePawn(AActor* Actor)
{
    ACharacter* Character=Cast<ACharacter>(Actor);
    if (!Character || !Character->IsA(DefaultPawnClass)) return;
    auto* Driver = Character->GetMesh();
    Driver->SetSkeletalMeshAsset(MannyMesh);
    Driver->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
    Driver->SetAnimInstanceClass(MannyGraph);
    auto* Camera=NewObject<USoulZiplineCamera>(Character);
    Camera->RegisterComponent(); Camera->Configure(Character);
}
USkeletalMeshComponent* ASoulZipline::PoseMesh(ACharacter* Character)
{
    return Character ? Character->GetMesh() : nullptr;
}

ASoulZipline::ASoulZipline()
{
    PrimaryActorTick.bCanEverTick = true;
    PrimaryActorTick.TickGroup = TG_PrePhysics;
    Cable = CreateDefaultSubobject<USplineComponent>(TEXT("RopeSpline"));
    SetRootComponent(Cable);
    ContactTrail=CreateDefaultSubobject<USoulZiplineTrail>(TEXT("ContactTrail"));
    ContactTrail->SetupAttachment(Cable);
    // Local displacement and tangent from Houjie cell 842GQ5B2C4HNTTIW3GV41U43A.
    Cable->SetSplinePoints({FVector::ZeroVector,FVector(8928.4661,-515.524504,-3687.9429)},ESplineCoordinateSpace::Local,true);
    Trolley=CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Grooved wheel and handrail"));
    Trolley->SetupAttachment(Cable);
    Trolley->ComponentTags.Add(TEXT("RopeTrolley"));
    Trolley->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Handle(TEXT("/Game/SoulZipline/Geometry/SM_ZiplineCarriage"));
    Trolley->SetStaticMesh(Handle.Object);
    Wheel=CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Sheave"));
    Wheel->SetupAttachment(Trolley);
    Wheel->SetRelativeLocation(FVector(0,0,10.25));
    Wheel->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Sheave(TEXT("/Game/SoulZipline/Geometry/SM_ZiplineWheel"));
    Wheel->SetStaticMesh(Sheave.Object);
    Distance=225.f;
}

void ASoulZipline::OnConstruction(const FTransform& Transform)
{
    Super::OnConstruction(Transform);
    BuildCable();
}
void ASoulZipline::BuildCable()
{
    TInlineComponentArray<USplineMeshComponent*> Old(this);
    for (auto* Piece : Old) Piece->DestroyComponent();
    Pieces.Reset();
    CablePhysics.Reset(Cable->GetSplineLength());
    UpdateTrolley();
    if (SegmentMeshes.IsEmpty()) return;
    const float PieceLength = Cable->GetSplineLength() / SegmentMeshes.Num();
    // Keep a smooth running strand under the wheel flanges between both terminal splices.
    const auto* Plain=SegmentMeshes.FindByPredicate([](const auto& M){return M && M->GetFName()==TEXT("SM_Rope_A_Middle_LP_001");});
    for (int32 Index=0; Index<SegmentMeshes.Num(); ++Index)
    {
        if (!SegmentMeshes[Index]) continue;
        auto* Piece = NewObject<USplineMeshComponent>(this);
        Piece->CreationMethod = EComponentCreationMethod::UserConstructionScript;
        Piece->SetupAttachment(Cable);
        Piece->SetMobility(EComponentMobility::Movable);
        Piece->SetStaticMesh((Index>0 && Index+1<SegmentMeshes.Num() && Plain) ? Plain->Get() : SegmentMeshes[Index].Get());
        if (RopeMaterial) Piece->SetMaterial(0,RopeMaterial);
        Piece->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        const float Start = Index*PieceLength, End = Start+PieceLength;
        const FTransform Frame=Cable->GetComponentTransform();
        const FVector P=Frame.InverseTransformPosition(Rail(Start)), Q=Frame.InverseTransformPosition(Rail(End));
        Piece->SetStartAndEnd(P,Q-P,Q,Q-P,false);
        Piece->SetStartScale(FVector2D(.65f),false);
        Piece->SetEndScale(FVector2D(.65f),false);
        Piece->RegisterComponent();
        Pieces.Add(Piece);
    }
}
void ASoulZipline::BeginPlay()
{
    Super::BeginPlay();
    BuildCable();
    if (RopeMaterial)
    {
        WindMaterial=UMaterialInstanceDynamic::Create(RopeMaterial,this);
        WindMaterial->SetScalarParameterValue(TEXT("Wind"),0.f);
        TInlineComponentArray<USplineMeshComponent*> Segments(this);
        for (auto* Piece : Segments) Piece->SetMaterial(0,WindMaterial);
    }
}
FVector ASoulZipline::Rail(float Dist) const
{
    const FVector2D Bend=CablePhysics.Sample(Dist);
    const FVector Side=Heading(Dist).RotateVector(FVector::RightVector);
    return Cable->GetLocationAtDistanceAlongSpline(Dist,ESplineCoordinateSpace::World)+Side*Bend.X+FVector::UpVector*Bend.Y;
}
FTransform ASoulZipline::TrolleyFrame() const
{
    const FVector Along=(Rail(Distance+2)-Rail(Distance-2)).GetSafeNormal();
    const FQuat Rotation=FRotationMatrix::MakeFromXZ(Along,FVector::UpVector).ToQuat();
    // Required axle height over one repeat of the strand, sampled against the groove and the rendered rope at scale 0.65.
    static constexpr float Profile[] = {
        10.303f, 10.302f, 10.302f, 10.302f, 10.301f, 10.301f, 10.273f, 10.191f,
        10.202f, 10.237f, 10.264f, 10.278f, 10.279f, 10.278f, 10.278f, 10.279f,
        10.299f, 10.268f, 10.230f, 10.190f, 10.150f, 10.112f, 10.059f, 10.047f,
        10.117f, 10.184f, 10.253f, 10.269f, 10.229f, 10.186f, 10.144f, 10.101f,
        10.098f, 10.138f, 10.175f, 10.217f, 10.256f, 10.286f, 10.280f, 10.191f,
        10.204f, 10.230f, 10.266f, 10.278f, 10.278f, 10.279f, 10.278f, 10.279f,
        10.303f, 10.302f, 10.302f, 10.303f, 10.302f, 10.302f, 10.273f, 10.190f,
        10.201f, 10.237f, 10.263f, 10.278f, 10.279f, 10.278f, 10.278f, 10.279f,
        10.303f
    };
    const float U=FMath::Frac(Distance/FMath::Max(1.f,Cable->GetSplineLength())*SegmentMeshes.Num())*(UE_ARRAY_COUNT(Profile)-1);
    const int32 I=FMath::Clamp(FMath::FloorToInt(U),0,int32(UE_ARRAY_COUNT(Profile))-2);
    const float Height=FMath::Lerp(Profile[I],Profile[I+1],U-I);
    return FTransform(Rotation,Rail(Distance)+Rotation.GetUpVector()*(Height-10.25f));
}
FVector ASoulZipline::GripPoint(bool Right) const
{
    return TrolleyFrame().TransformPosition(FVector(0,Right?17.0:-17.0,-24));
}
FVector ASoulZipline::PromptAnchor() const {return Rail(0)-FVector::UpVector*170;}
FVector ASoulZipline::HangingOrigin() const
{
    const FVector GripCenter=(GripPoint(true)+GripPoint(false))*.5;
    const FVector Ref=Body->GetComponentTransform().TransformPosition(Anim->GripCenterLocal())-Rider->GetActorLocation();
    return GripCenter-Ref;
}
void ASoulZipline::UpdateTrolley()
{
    Trolley->SetWorldTransform(TrolleyFrame());
    Wheel->SetRelativeRotation(FRotator(-FMath::RadiansToDegrees(Distance/6.9f),0,0));
}
void ASoulZipline::UpdateGeometry()
{
    UpdateTrolley();
    const float Span=Cable->GetSplineLength()/FMath::Max(1,Pieces.Num());
    const FTransform& ToWorld=Cable->GetComponentTransform();
    for(int32 I=0;I<Pieces.Num();++I)
    {
        auto* Piece=Pieces[I].Get();
        const float A=I*Span,B=(I+1)*Span;
        const FVector P=ToWorld.InverseTransformPosition(Rail(A)), Q=ToWorld.InverseTransformPosition(Rail(B));
        if(Piece->GetStartPosition().Equals(P,.045) && Piece->GetEndPosition().Equals(Q,.045)) continue;
        Piece->SetStartAndEnd(P,Q-P,Q,Q-P,true);
    }
}
void ASoulZipline::DriveTrolley(float Dt)
{
    const float Gain=(MaxSlideSpeed-Speed)*(1-FMath::Exp(-Dt));
    Distance=FMath::Min(Distance+MaxSlideSpeed*Dt-Gain,Cable->GetSplineLength()-EndDistance);
    Speed+=Gain;
}

FRotator ASoulZipline::Heading(float Dist) const { return FRotator(0,Cable->GetDirectionAtDistanceAlongSpline(Dist,ESplineCoordinateSpace::World).Rotation().Yaw,0); }
bool ASoulZipline::CanUse(const ACharacter* Character) const
{
    if (!Character || IsBusy() || Distance>450 || !Character->GetCharacterMovement()->IsMovingOnGround()) return false;
    const FVector Local = Heading(0).UnrotateVector(Character->GetActorLocation()-Rail(0));
    return Local.X >= -420 && Local.X <= 120 && FMath::Abs(Local.Y) <= 165 && Local.Z < 0 && Local.Z > -420;
}
bool ASoulZipline::Interact(ACharacter* Character)
{
    if (!CanUse(Character)) return false;
    const auto* Mount = EvaluatePhaseChooser({EZiplineQueryPhase::Mount});
    const auto* Ride = EvaluatePhaseChooser({EZiplineQueryPhase::Ride});
    const auto* Dismount = EvaluatePhaseChooser({EZiplineQueryPhase::Dismount});
    float Begin, End;
    if (!IsPlayable(Mount) || Mount->Phase != ESoulClip::Mount || !Mount->FindWarpWindow(Begin, End) ||
        !IsPlayable(Ride) || Ride->Phase != ESoulClip::Ride ||
        !IsPlayable(Dismount) || Dismount->Phase != ESoulClip::Dismount || !Dismount->FindWarpWindow(Begin, End))
        return false;

    auto* Mesh = Character->GetMesh();
    auto* Instance = Mesh ? Cast<USoulZiplineAnimation>(Mesh->GetAnimInstance()) : nullptr;
    if (!Instance) return false;
    Rider = Character;
    Body = Mesh;
    Anim = Instance;
    Anim->GripStyle = GripStyle;
    ClosedHandsClip = Ride->Clip;
    StartTraversal();
    return IsBusy();
}

void ASoulZipline::StartTraversal_Implementation()
{
    PrepareRiderPose();
    LockRiderMovement();
    SelectEntryPhase();
}

void ASoulZipline::PrepareRiderPose()
{
    Body->AddTickPrerequisiteActor(this);
}

void ASoulZipline::LockRiderMovement()
{
    auto* Move = Rider->GetCharacterMovement();
    auto* Capsule = Rider->GetCapsuleComponent();
    SavedDynamic = Capsule->GetCollisionResponseToChannel(ECC_WorldDynamic);
    bRestoredCollision = false;
    bSavedOrient = Move->bOrientRotationToMovement;
    Move->StopMovementImmediately();
    Move->bOrientRotationToMovement = false;
    Rider->StopJumping();
    Move->SetMovementMode(MOVE_Flying);
    Capsule->SetCollisionResponseToChannel(ECC_WorldDynamic,ECR_Ignore);
    LockedController = Cast<APlayerController>(Rider->GetController());
    if (LockedController.IsValid()) LockedController->SetIgnoreMoveInput(true);
}

void ASoulZipline::SelectEntryPhase()
{
    EntryHeading = Rider->GetActorRotation();
    const float YawDelta = FMath::FindDeltaAngleDegrees(EntryHeading.Yaw, Heading(0).Yaw);
    Speed = 0;
    EnterAction(EvaluatePhaseChooser({EZiplineQueryPhase::Entry, YawDelta}));
}
FVector ASoulZipline::Landing(ACharacter* Character) const
{
    const float Length = Cable->GetSplineLength();
    const FVector End = Rail(Length) + Heading(Length).Vector()*300;
    FHitResult Hit;
    FCollisionQueryParams Query(SCENE_QUERY_STAT(ZiplineLanding),false,Character);
    Query.AddIgnoredActor(this);
    const bool Ground = GetWorld()->LineTraceSingleByChannel(Hit,End+FVector::UpVector*80,End-FVector::UpVector*1600,ECC_Visibility,Query);
    const float HalfHeight = Character->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
    return (Ground ? Hit.ImpactPoint : End-FVector::UpVector*210) + FVector::UpVector*(HalfHeight+2.f);
}
const UZiplineActionAsset* ASoulZipline::EvaluatePhaseChooser(const FZiplineChooserContext& Context) const
{
    return UZiplineActionAsset::Choose(PhaseChooser, Context);
}

void ASoulZipline::ShowActiveAction()
{
    Anim->ShowAction(ActiveAction->Clip, ClosedHandsClip, Phase, Clock, ActiveAction->BlendIn);
}

void ASoulZipline::EnterAction(const UZiplineActionAsset* Action)
{
    if (!IsPlayable(Action) || Action->Phase == ESoulClip::Idle)
    {
        Release(false);
        return;
    }
    const bool bHasWarp = Action->FindWarpWindow(ActiveWarpBegin, ActiveWarpEnd);
    if ((Action->Phase == ESoulClip::Mount || Action->Phase == ESoulClip::Dismount) && !bHasWarp)
    {
        Release(false);
        return;
    }
    ActiveAction = Action;
    Phase = Action->Phase;
    bCanCancel = false;
    Clock = 0;
    PhaseOrigin = Rider->GetActorLocation();
    PhaseHeading = Heading(Phase==ESoulClip::Dismount ? Cable->GetSplineLength() : 0);
    if (Phase == ESoulClip::Mount)
    {
        Target=HangingOrigin();
        Rider->SetActorRotation(PhaseHeading);
    }
    else if (Phase == ESoulClip::Ride)
    {
        ContactTrail->Start(Trolley);

        if (LockedController.IsValid() && SlideFeedback)
        {
            FForceFeedbackParameters Params; Params.Tag=FeedbackTag; Params.bLooping=true;
            LockedController->ClientPlayForceFeedback(SlideFeedback,Params);
        }
    }
    else if (Phase == ESoulClip::Dismount)
    {
        ContactTrail->Stop();
        Target = Landing(Rider);
        ExitSpeed=Speed; ExitTravel=Distance;
        if (Friction) Friction->FadeOut(.5f,0);
        if (LockedController.IsValid()) LockedController->ClientStopForceFeedback(nullptr,FeedbackTag);
    }
    Anim->GripWeight = Action->EvalGripWeight(Clock);
    ShowActiveAction();
    UE_LOG(LogTemp,Display,TEXT("SoulZipline phase=%d distance=%.1f"),int32(Phase),Distance);
}
FVector ASoulZipline::WarpRoot(float Time,float Begin,float End) const
{
    const FVector Travel = ActiveAction->RootTravel(Time);
    const FVector RawEnd = ActiveAction->RootTravel(End);
    // Distribute the world-space correction according to forward travel during the authored window.
    const double StartX = ActiveAction->RootTravel(Begin).X;
    const double Alpha = FMath::Clamp((Travel.X - StartX) / FMath::Max(RawEnd.X - StartX, 1.0), 0., 1.);
    return PhaseOrigin + PhaseHeading.RotateVector(Travel) + Alpha * (Target - PhaseOrigin - PhaseHeading.RotateVector(RawEnd));
}
void ASoulZipline::Cue(FName Name,bool bLoop)
{
    auto* Sound = Sounds.Find(Name);
    if (!Sound || !*Sound || !Rider) return;
    if (bLoop)
    {
        if (Friction) Friction->Stop();
        Friction = UGameplayStatics::SpawnSoundAttached(*Sound,Trolley);
    }
    else UGameplayStatics::SpawnSoundAttached(*Sound,Rider->GetMesh());
}
void ASoulZipline::EventsBetween(float From,float To)
{
    for (const FAnimNotifyEvent& Event : ActiveAction->Source->Notifies)
    {
        const float Time = Event.GetTime();
        if (Time < From || Time >= To) continue;
        const auto* Notify = Cast<UAnimNotify_ZiplineEvent>(Event.Notify);
        if (!Notify) continue;
        if (Notify->bEnableCancelWindow) bCanCancel = true;
        switch (Notify->Kind)
        {
        case EZiplineEventKind::Cue: Cue(Notify->EventName); break;
        case EZiplineEventKind::CueLoop: Cue(Notify->EventName, true); break;
        case EZiplineEventKind::FadeOutFriction:
            if (Friction) Friction->FadeOut(Notify->FadeOutDuration, 0.f);
            break;
        case EZiplineEventKind::MountFeedback:
            if (LockedController.IsValid() && MountFeedback)
            {
                FForceFeedbackParameters Params;
                Params.Tag = FeedbackTag;
                LockedController->ClientPlayForceFeedback(MountFeedback, Params);
            }
            break;
        case EZiplineEventKind::Marker:
            OnTimelineMarker.Broadcast(Rider, Notify->EventName);
            if (!ActiveAction) return;
            break;
        case EZiplineEventKind::RestoreCollision:
            Rider->GetCapsuleComponent()->SetCollisionResponseToChannel(ECC_WorldDynamic, SavedDynamic);
            bRestoredCollision = true;
            break;
        case EZiplineEventKind::EnterFalling:
            Rider->GetCharacterMovement()->SetMovementMode(MOVE_Falling);
            break;
        }
    }
}
void ASoulZipline::Step_Implementation(float DeltaSeconds)
{
    float PreviousTime;
    switch (AdvancePhaseClock(DeltaSeconds, PreviousTime))
    {
    case ESoulClip::TurnLeft:
    case ESoulClip::TurnRight: UpdateEntryTurn(); break;
    case ESoulClip::Mount: UpdateMount(DeltaSeconds); break;
    case ESoulClip::Ride: UpdateRide(DeltaSeconds, PreviousTime); break;
    case ESoulClip::Dismount: UpdateDismount(PreviousTime); break;
    default: break;
    }
}

ESoulClip ASoulZipline::AdvancePhaseClock(float Dt, float& Previous)
{
    Previous = Clock;
    if (!ActiveAction) return ESoulClip::Idle;
    Clock += Dt * ActiveAction->EvalRate(Clock);
    EventsBetween(Previous, Clock);
    return Phase;
}

void ASoulZipline::UpdateEntryTurn()
{
    const float Alpha = FMath::SmoothStep(0.f,ActiveAction->Duration*.5f,Clock);
    const FVector Travel = EntryHeading.RotateVector(ActiveAction->RootTravel(FMath::Min(Clock,ActiveAction->Duration)));
    Rider->SetActorLocationAndRotation(PhaseOrigin+Travel,FQuat::Slerp(EntryHeading.Quaternion(),PhaseHeading.Quaternion(),Alpha));
    ShowActiveAction();
    if (Clock>=ActiveAction->Duration) EnterAction(EvaluatePhaseChooser({EZiplineQueryPhase::Mount}));
}

void ASoulZipline::UpdateMount(float Dt)
{
    Anim->GripWeight = ActiveAction->EvalGripWeight(Clock);
    if(Clock>=ActiveWarpEnd) DriveTrolley(Dt);
    Target=HangingOrigin();
    const FVector Root=WarpRoot(FMath::Min(Clock,ActiveWarpEnd),ActiveWarpBegin,ActiveWarpEnd);
    Rider->SetActorLocation(Root);
    ShowActiveAction();
    if (Clock>=ActiveAction->Duration) EnterAction(EvaluatePhaseChooser({EZiplineQueryPhase::Ride}));
}

void ASoulZipline::UpdateRide(float Dt, float Previous)
{
    DriveTrolley(Dt);
    if (ActiveAction->bLooping && Clock >= ActiveAction->Duration)
    {
        Clock = FMath::Fmod(Clock, ActiveAction->Duration);
        EventsBetween(0.f, Clock);
        if (!ActiveAction) return;
    }
    Rider->SetActorRotation(Heading(Distance));
    Rider->SetActorLocation(HangingOrigin());
    Anim->GripWeight = ActiveAction->EvalGripWeight(Clock);
    ShowActiveAction();
    if (Distance>=Cable->GetSplineLength()-EndDistance) EnterAction(EvaluatePhaseChooser({EZiplineQueryPhase::Dismount}));
}

void ASoulZipline::UpdateDismount(float Previous)
{
    const float StopDistance=FMath::Max(1.f,Cable->GetSplineLength()-90-ExitTravel);
    const float BrakeTime=2*StopDistance/FMath::Max(1.f,ExitSpeed);
    const float Brake=FMath::Min(Clock,BrakeTime);
    Distance=ExitTravel+ExitSpeed*Brake*(1-.5f*Brake/BrakeTime);
    Anim->GripWeight = ActiveAction->EvalGripWeight(Clock);
    FVector Position=WarpRoot(FMath::Min(Clock,ActiveAction->Duration),ActiveWarpBegin,ActiveWarpEnd);
    // Match the outgoing trolley velocity at release and decay that correction to zero at foot contact.
    const FVector SourceVelocity=PhaseHeading.RotateVector(ActiveAction->RootTravel(1.f/60)*60);
    const FVector Tangent=(Rail(ExitTravel+1)-Rail(ExitTravel-1)).GetSafeNormal();
    const float Remaining=1-FMath::Clamp(Clock/ActiveWarpEnd,0.f,1.f);
    Position+=(Tangent*ExitSpeed-SourceVelocity)*Clock*Remaining*Remaining;
    if (Clock>=ActiveWarpEnd) Position.Z = Target.Z;
    Rider->SetActorLocation(Position);
    ShowActiveAction();
    if (Previous < ActiveWarpEnd && Clock >= ActiveWarpEnd) Rider->GetCharacterMovement()->SetMovementMode(MOVE_Walking);
    if (Clock>=ActiveAction->Duration) Release(true);
}
void ASoulZipline::Release_Implementation(bool bFinish)
{
    StopTraversalFeedback();
    RestoreRiderMovement(bFinish);
    ClearRiderPose(bFinish);
}

void ASoulZipline::StopTraversalFeedback()
{
    ContactTrail->Stop();
    if (Friction) { Friction->Stop(); Friction=nullptr; }
    if (LockedController.IsValid())
    {
        LockedController->SetIgnoreMoveInput(false);
        LockedController->ClientStopForceFeedback(nullptr,FeedbackTag);
    }
    LockedController.Reset();
}

void ASoulZipline::RestoreRiderMovement(bool bFinish)
{
    if (IsValid(Rider))
    {
        if (!bRestoredCollision) Rider->GetCapsuleComponent()->SetCollisionResponseToChannel(ECC_WorldDynamic,SavedDynamic);
        auto* Move=Rider->GetCharacterMovement();
        Move->bOrientRotationToMovement=bSavedOrient;
        Move->StopMovementImmediately();
        Move->SetMovementMode(bFinish ? MOVE_Walking : MOVE_Falling);
        if(IsValid(Body)) Body->RemoveTickPrerequisiteActor(this);
    }
}

void ASoulZipline::ClearRiderPose(bool bFinish)
{
    if (IsValid(Anim)) Anim->ResumeLocomotion();
    ActiveAction = nullptr;
    ClosedHandsClip = nullptr;
    bCanCancel = false;
    Body=nullptr; Rider=nullptr; Anim=nullptr; Phase=ESoulClip::Idle;
    UE_LOG(LogTemp,Display,TEXT("SoulZipline released finish=%d"),bFinish);
}
void ASoulZipline::HandleUseKey()
{
    if(auto* PC=GetWorld()->GetFirstPlayerController()) Interact(Cast<ACharacter>(PC->GetPawn()));
}
void ASoulZipline::EndPlay(const EEndPlayReason::Type Reason)
{
    if (IsBusy()) Release(false);
    Super::EndPlay(Reason);
}
void ASoulZipline::ResetAtStart(ACharacter* Character)
{
    if (!Character) return;
    if (IsBusy()) Release(false);
    Distance=225; Speed=0; UpdateGeometry();
    for (TActorIterator<APlayerStart> It(GetWorld()); It; ++It)
    {
        FVector StartLoc=It->GetActorLocation();
        const float CharHalf=Character->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
        const float StartHalf=It->GetCapsuleComponent() ? It->GetCapsuleComponent()->GetScaledCapsuleHalfHeight() : 92.f;
        if(CharHalf>StartHalf) StartLoc.Z+=(CharHalf-StartHalf);
        Character->TeleportTo(StartLoc,It->GetActorRotation());
        Character->GetCharacterMovement()->StopMovementImmediately();
        Character->GetCharacterMovement()->SetMovementMode(MOVE_Falling);
        if (Character->Controller) Character->Controller->SetControlRotation(It->GetActorRotation());
        break;
    }
}
void ASoulZipline::Tick(float Dt)
{
    Super::Tick(Dt);
    ZiplineTick(Dt);
}

void ASoulZipline::ZiplineTick_Implementation(float DeltaSeconds)
{
    UpdateZiplineAbility(DeltaSeconds);
}

void ASoulZipline::UpdateZiplineAbility_Implementation(float DeltaSeconds)
{
    SimulateCable(DeltaSeconds);
    UpdateGeometry();
    if (ProcessTraversalInput())
    {
        AdvanceTraversalSubsteps(DeltaSeconds);
        UpdateTrolley();
        ApplyGripTargets();
    }
}

void ASoulZipline::SimulateCable(float Dt)
{
    CablePhysics.Advance(Dt,Distance,IsBusy() && Anim ? Anim->GripWeight : 0.f);
}

bool ASoulZipline::ProcessTraversalInput()
{
    auto* PC=GetWorld()->GetFirstPlayerController();
    if (!PC) return false;
    auto* Player=Cast<ACharacter>(PC->GetPawn());
    if (IsBusy() && (!IsValid(Rider) || Player!=Rider)) Release(false);
    if (!IsBusy() && Player && Player->GetActorLocation().Z < Rail(Cable->GetSplineLength()).Z-650)
    {
        ResetAtStart(Player);
        return false;
    }
    if (PC->WasInputKeyJustPressed(EKeys::R) || PC->WasInputKeyJustPressed(EKeys::Gamepad_Special_Right)) { ResetAtStart(Player); return false; }
    if (!InputComponent)
    {
        InputPriority=20;
        EnableInput(PC);
        if(InputComponent)
        {
            for(const FKey Key:{EKeys::SpaceBar,EKeys::Gamepad_FaceButton_Bottom})
                InputComponent->BindKey(Key,IE_Pressed,this,&ASoulZipline::HandleUseKey).bConsumeInput=false;
        }
    }
    if (bCanCancel)
    {
        const bool bJump = PC->WasInputKeyJustPressed(EKeys::SpaceBar) || PC->WasInputKeyJustPressed(EKeys::Gamepad_FaceButton_Bottom);
        const bool bMove = PC->IsInputKeyDown(EKeys::W) || PC->IsInputKeyDown(EKeys::A) ||
            PC->IsInputKeyDown(EKeys::S) || PC->IsInputKeyDown(EKeys::D) ||
            FMath::Abs(PC->GetInputAnalogKeyState(EKeys::Gamepad_LeftX))>.2f ||
            FMath::Abs(PC->GetInputAnalogKeyState(EKeys::Gamepad_LeftY))>.2f;
        if (bJump || bMove)
        {
            Release(true);
            if (bJump && Player) Player->Jump();
            return false;
        }
    }
    return IsBusy();
}

void ASoulZipline::AdvanceTraversalSubsteps(float Dt)
{
    // Bound clock integration across low frame rates. All cue windows use crossings.
    while (Dt>UE_SMALL_NUMBER && IsBusy())
    {
        const float Slice=FMath::Min(Dt,1.f/60); Step(Slice); Dt-=Slice;
    }
}

void ASoulZipline::ApplyGripTargets()
{
    if(Anim)
    {
        Anim->GripTargets[0]=GripPoint(false); Anim->GripTargets[1]=GripPoint(true);
    }
}
class FZiplinePromptDevice final : public IInputProcessor
{
public:
    bool bGamepad=false;
    void Tick(float,FSlateApplication&,TSharedRef<ICursor>) override {}
    bool HandleKeyDownEvent(FSlateApplication&,const FKeyEvent& Event) override
    {
        bGamepad=Event.GetKey().IsGamepadKey();
        return false;
    }
    bool HandleAnalogInputEvent(FSlateApplication&,const FAnalogInputEvent& Event) override
    {
        if(Event.GetKey().IsGamepadKey() && FMath::Abs(Event.GetAnalogValue())>.25f) bGamepad=true;
        return false;
    }
    bool HandleMouseMoveEvent(FSlateApplication&,const FPointerEvent& Event) override
    {
        if(Event.GetCursorDelta().SizeSquared()>4) bGamepad=false;
        return false;
    }
    bool HandleMouseButtonDownEvent(FSlateApplication&,const FPointerEvent&) override
    {
        bGamepad=false;
        return false;
    }
};
void ASoulZiplineHUD::BeginPlay()
{
    Super::BeginPlay();
    if(FSlateApplication::IsInitialized())
    {
        PromptDevice=MakeShared<FZiplinePromptDevice>();
        FSlateApplication::Get().RegisterInputPreProcessor(PromptDevice);
    }
}
void ASoulZiplineHUD::EndPlay(const EEndPlayReason::Type Reason)
{
    if(PromptDevice && FSlateApplication::IsInitialized()) FSlateApplication::Get().UnregisterInputPreProcessor(PromptDevice);
    PromptDevice.Reset();
    if(Prompt) Prompt->RemoveFromParent();
    Super::EndPlay(Reason);
}
void ASoulZiplineHUD::DrawHUD()
{
    Super::DrawHUD();
    if(!Canvas || !PlayerOwner || !PlayerOwner->GetLocalPlayer()) return;
    if(!Prompt)
    {
        Prompt=CreateWidget<UPlumPoleInteractPromptWidget>(PlayerOwner,UPlumPoleInteractPromptWidget::StaticClass());
        if(!Prompt) return;
        Prompt->AddToPlayerScreen();
        Prompt->SetAlignmentInViewport(FVector2D(.5,.5));
        Prompt->SetVisibility(ESlateVisibility::HitTestInvisible);
    }
    for(TActorIterator<ASoulZipline> It(GetWorld());It;++It)
    {
        ACharacter* Player=Cast<ACharacter>(PlayerOwner->GetPawn());
        FVector2D Screen;
        const FVector Anchor=It->PromptAnchor();
        const bool InFront=PlayerOwner->ProjectWorldLocationToScreen(Anchor,Screen,true);
        const FVector2D Center(Canvas->ClipX*.5,Canvas->ClipY*.5);
        const FVector2D Limit=Center-FVector2D(44);
        FVector2D D=Screen-Center;
        if(!InFront)
        {
            FVector Eye; FRotator View; PlayerOwner->GetPlayerViewPoint(Eye,View);
            const FVector Local=View.UnrotateVector(Anchor-Eye);
            D=FVector2D(Local.Y,-Local.Z).GetSafeNormal()*Canvas->ClipX;
            if(D.IsNearlyZero()) D=FVector2D(0,Canvas->ClipY);
        }
        const double Scale=FMath::Max(FMath::Abs(D.X)/FMath::Max(1.,Limit.X),FMath::Abs(D.Y)/FMath::Max(1.,Limit.Y));
        const bool Offscreen=!InFront || Scale>1;
        Prompt->SetPositionInViewport(Center+D/FMath::Max(1.,Scale),true);
        Prompt->SetScreenAngle(FMath::RadiansToDegrees(FMath::Atan2(D.Y,D.X)));
        if(auto* Devices=GEngine->GetEngineSubsystem<UInputDeviceSubsystem>())
        {
            const auto Device=Devices->GetMostRecentlyUsedHardwareDevice(PlayerOwner->GetLocalPlayer()->GetPlatformUserId());
            Prompt->SetUsingGamepad(PromptDevice && PromptDevice->bGamepad);
            const FString ID=Device.HardwareDeviceIdentifier.ToString();
            Prompt->SetGamepadIconStyle((ID.Contains(TEXT("Dual"))||ID.Contains(TEXT("PlayStation"))) ? EPlumPoleGamepadIconStyle::PlayStation : EPlumPoleGamepadIconStyle::Xbox);
        }
        auto State=EPlumPoleInteractUIState::None;
        if(Player && !It->IsBusy() && It->TrolleyDistance()<450 && FVector::DistSquared(Player->GetActorLocation(),Anchor)<FMath::Square(800.f))
        {
            if(It->CanUse(Player)) State=Offscreen ? EPlumPoleInteractUIState::InputActionScreen : EPlumPoleInteractUIState::InputAction;
            else State=Offscreen ? EPlumPoleInteractUIState::VirtualScreen : EPlumPoleInteractUIState::Virtual;
        }
        Prompt->TransitionToState(State); Prompt->AdvanceAnimation(GetWorld()->GetDeltaSeconds());
        break;
    }
}
