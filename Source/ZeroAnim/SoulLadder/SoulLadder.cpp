#include "SoulLadder.h"
#include "SoulLadderAnimNotifies.h"
#include "Animation/AnimNotifyQueue.h"
#include "Engine/SkeletalMesh.h"
#include "UObject/ConstructorHelpers.h"
#include "../PlumPoleInteractPromptWidget.h"
#include "../SoulZipline/SoulZiplineCamera.h"
#include "Animation/AnimSequence.h"
#include "Components/CapsuleComponent.h"
#include "Components/AudioComponent.h"
#include "GameFramework/ForceFeedbackEffect.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/LocalPlayer.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/InputDeviceSubsystem.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/SpringArmComponent.h"
#include "Kismet/GameplayStatics.h"
#include "Sound/SoundBase.h"

namespace
{
constexpr double LadderRungPitch=50.0, RungBaseZ=30.0, CaptureHeight=1704.0, BodyX=-60.0;

template<typename T>
T CatmullRom(const T& P0, const T& P1, const T& P2, const T& P3, float A)
{
    const float A2 = A * A;
    const float A3 = A2 * A;
    return ((P1 * 2.f)
        + (P2 - P0) * A
        + (P0 * 2.f - P1 * 5.f + P2 * 4.f - P3) * A2
        + (-P0 + P1 * 3.f - P2 * 3.f + P3) * A3) * 0.5f;
}

// Motion keys use an evenly sampled Montage cursor, with unwrapped angles at the +/-180 seam.
// Catmull-Rom cubic interpolation keeps position and facing C1-smooth at 60/120/240 FPS.
FLadderMotionKey SampleMotion(const TArray<FLadderMotionKey>& Keys,float Time)
{
    if(Time<=Keys[0].Cursor)return Keys[0];
    if(Time>=Keys.Last().Cursor)return Keys.Last();
    const int32 LastIdx=Keys.Num()-1;
    const float U=(Time-Keys[0].Cursor)/(Keys.Last().Cursor-Keys[0].Cursor)*LastIdx;
    const int32 I=FMath::Clamp(FMath::FloorToInt(U),0,LastIdx-1);
    const float A=FMath::Clamp((Time-Keys[I].Cursor)/FMath::Max(1.e-5f,Keys[I+1].Cursor-Keys[I].Cursor),0.f,1.f);
    const int32 I0=FMath::Max(0,I-1);
    const int32 I3=FMath::Min(LastIdx,I+2);
    FLadderMotionKey K;
    K.Center=CatmullRom(Keys[I0].Center,Keys[I].Center,Keys[I+1].Center,Keys[I3].Center,A);
    K.Facing=CatmullRom(Keys[I0].Facing,Keys[I].Facing,Keys[I+1].Facing,Keys[I3].Facing,A);
    K.ViewYaw=FMath::Lerp(Keys[I].ViewYaw,Keys[I+1].ViewYaw,A);
    K.ViewPitch=FMath::Lerp(Keys[I].ViewPitch,Keys[I+1].ViewPitch,A);
    K.EyeOffset=FMath::Lerp(Keys[I].EyeOffset,Keys[I+1].EyeOffset,A);
    return K;
}
}
ASoulLadderGameMode::ASoulLadderGameMode(){HUDClass=AHUD::StaticClass();}

ASoulLadder::ASoulLadder()
{
    static ConstructorHelpers::FObjectFinder<UAnimSequence> Grip(TEXT("/Game/SoulLadder/Animations/Manny/Manny_Hun_Ladder_Up_L"));
    GripPose = Grip.Object;
    static ConstructorHelpers::FClassFinder<USoulLadderAnimation> Graph(TEXT("/Game/SoulLadder/Character/ABP_LadderManny"));
    LadderAnimGraph = Graph.Class;
    PrimaryActorTick.bCanEverTick=true;
    SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("LadderOrigin")));
    Sections=CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("Wooden sections"));
    Sections->SetupAttachment(RootComponent);
    Cap=CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Ledge cap")); Cap->SetupAttachment(RootComponent);
    Sections->SetCollisionProfileName(TEXT("BlockAll")); Cap->SetCollisionEnabled(ECollisionEnabled::NoCollision);
}
void ASoulLadder::OnConstruction(const FTransform& Transform)
{
    Super::OnConstruction(Transform);
    Sections->SetStaticMesh(SectionMesh); Sections->ClearInstances();
    const int32 RungCount=FMath::Max(4,FMath::RoundToInt((LandingHeight-25.f)/float(LadderRungPitch)));
    Sections->AddInstance(FTransform(FRotator(0,90,0),FVector(0,0,-25.0)));
    for(int32 I=0;I<RungCount-1;++I)
        Sections->AddInstance(FTransform(FRotator(0,90,0),FVector(0,0,25.0+I*LadderRungPitch)));
    Cap->SetStaticMesh(TopMesh);
    Cap->SetRelativeLocationAndRotation(FVector(0,0,25.0+(RungCount-1)*LadderRungPitch),FRotator(0,90,0));
}
void ASoulLadder::BeginPlay()
{
    Super::BeginPlay();
    Controller=GetWorld()->GetFirstPlayerController();
    if(auto* PC=Controller.Get())
    {
        AddTickPrerequisiteActor(PC);
        InputPriority=25; EnableInput(PC);
        for(FKey Key:{EKeys::SpaceBar,EKeys::Gamepad_FaceButton_Bottom})
            InputComponent->BindKey(Key,IE_Pressed,this,&ASoulLadder::AttachAtEnd).bConsumeInput=false;
    }
}
void ASoulLadder::EndPlay(const EEndPlayReason::Type Reason)
{
    Release();
    if(TransitionArm.IsValid())
    {
        TransitionArm->SocketOffset=SavedSocket;
        TransitionArm->TargetArmLength=SavedArmLength;
    }
    if(Prompt) Prompt->RemoveFromParent();
    Super::EndPlay(Reason);
}
void ASoulLadder::Tick(float Dt)
{
    Super::Tick(Dt);
    LadderTick(Dt);
    UpdateCamera(Dt);
}
void ASoulLadder::UpdateCamera(float Dt)
{
    if(!TransitionArm.IsValid())return;
    auto* Arm=TransitionArm.Get();
    const FVector Goal=Rider && !bKeepShoulderComposition ? FVector(0,0,-30) : SavedSocket;
    Arm->SocketOffset=FMath::Lerp(Arm->SocketOffset,Goal,1.-FMath::Exp(-6.*Dt));
    if(Rider)
    {
        const auto* TP=FindActiveTimeline();
        if(!TP)
        {
            Arm->TargetArmLength=FMath::Lerp(Arm->TargetArmLength,350.f,1.f-FMath::Exp(-2.f*Dt));
            return;
        }
        const auto& T=*TP;
        const bool TopMount=GetRole() == ELadderActionRole::TopEntry;
        const bool Scripted=T.CameraEnd>T.CameraStart && SourceTime>=T.CameraStart && SourceTime<=T.CameraEnd;
        const float TargetDist=Scripted ? T.CameraDistance : 350.f;
        Arm->TargetArmLength=FMath::Lerp(Arm->TargetArmLength,TargetDist,1.f-FMath::Exp(-(Scripted?6.f:1.f)*Dt));
        if(Scripted && Controller.IsValid())
        {
            const float PitchAlpha=FMath::SmoothStep(T.CameraStart,T.CameraStart+FMath::Max(.01f,T.CameraKey),SourceTime);
            const float YawAlpha=TopMount
                ? FMath::SmoothStep(0.15f,1.50f,SourceTime)
                : PitchAlpha;
            const float Yaw=CameraBaseYaw+YawAlpha*CameraYawTravel;
            const float PitchGoal=CameraBasePitch+PitchAlpha*FMath::FindDeltaAngleDegrees(CameraBasePitch,0.f);
            FRotator View=Controller->GetControlRotation();
            View.Yaw+=FMath::FindDeltaAngleDegrees(LastCameraYaw,Yaw);
            View.Pitch+=FMath::FindDeltaAngleDegrees(LastCameraPitch,PitchGoal);
            Controller->SetControlRotation(View);
            LastCameraYaw=Yaw; LastCameraPitch=PitchGoal;
        }
    }
    else
    {
        Arm->TargetArmLength=FMath::Lerp(Arm->TargetArmLength,SavedArmLength,1.f-FMath::Exp(-6.f*Dt));
        if(Arm->SocketOffset.Equals(Goal,.03) && FMath::IsNearlyEqual(Arm->TargetArmLength,SavedArmLength,.1f))
        {
            Arm->SocketOffset=Goal; Arm->TargetArmLength=SavedArmLength;
            Arm->RemoveTickPrerequisiteActor(this); TransitionArm.Reset();
        }
    }
}
FVector ASoulLadder::Deck(bool Upper) const
{
    return GetActorTransform().TransformPosition(Upper ? FVector(156,0,LandingHeight) : FVector(-104,0,0));
}
int32 ASoulLadder::NearbyEnd(ACharacter* Pawn) const
{
    if(!Pawn || Rider || !Pawn->GetCharacterMovement()->IsMovingOnGround()) return -1;
    const FVector Feet=Pawn->GetActorLocation()-FVector::UpVector*Pawn->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
    for(int32 I=0;I<2;++I)
    {
        const FVector D=GetActorQuat().UnrotateVector(Feet-Deck(I!=0));
        if(I==1 && FMath::Abs(D.X)<=200 && FMath::Abs(D.Y)<=120 && FMath::Abs(D.Z)<=80) return I;
        if(I==0 && FMath::Abs(D.Z)<65 && FVector::DistSquared2D(Feet,GetActorLocation())<=FMath::Square(300.)) return I;
    }
    return -1;
}
void ASoulLadder::AttachAtEnd()
{
    if(Rider) return;
    auto* PC=Controller.Get(); auto* Pawn=PC ? Cast<ACharacter>(PC->GetPawn()) : nullptr;
    int32 End=NearbyEnd(Pawn); if(End<0 || PC->IsMoveInputIgnored()) return;
    const FVector Approach=GetActorTransform().InverseTransformPosition(Pawn->GetActorLocation());
    Body = Pawn->GetMesh();
    if (!Body || !Body->GetSkeletalMeshAsset() || !LadderAnimGraph) return;
    RideContext.bAlternateVariant = bNextAlternateTop;
    RideContext.ApproachX = Approach.X;
    RideContext.ApproachY = Approach.Y;
    RideContext.Speed2D = Pawn->GetVelocity().Size2D();
    const FSelectedPhase Entry = SelectPhase(ELadderQueryPhase::Entry, End != 0);
    if (!Entry.IsValid() || !SelectPhase(ELadderQueryPhase::Loop, End != 0).IsValid() ||
        !SelectPhase(ELadderQueryPhase::Exit, End != 0).IsValid()) return;
    FPoseSnapshot Ground; Body->SnapshotPose(Ground);
    // Reuse existing ladder AnimInstance on repeat climbs to avoid synchronous AnimInstance rebuild hitches.
    auto* ExistingAnim=Cast<USoulLadderAnimation>(Body->GetAnimInstance());
    if(!ExistingAnim || ExistingAnim->GetClass()!=LadderAnimGraph)
    {
        Body->SetAnimInstanceClass(LadderAnimGraph);
        ExistingAnim=Cast<USoulLadderAnimation>(Body->GetAnimInstance());
    }
    Anim=ExistingAnim;
    if(!Anim) return;
    Anim->ReturnDuration=0;Anim->Primary=nullptr;Anim->Secondary=nullptr;
    Anim->GroundLocalPose=MoveTemp(Ground.LocalTransforms); ++Anim->GroundPoseRevision;
    if(End)bNextAlternateTop=!bNextAlternateTop;
    Rider=Pawn; bDescending=End==1; bExiting=bAtBoundary=bCanCancel=bPromptHiddenForRide=false;
    bBrakingFromDown=bPendingUpReverse=bReversingToDown=false;
    LatchedLeftRung=HandoffRightRung=-1; ActiveLeaps.Reset(); PriorClipRate=1.f; ActiveBlendIn=0.25f; CachedEntryCursor=0.f;
    InertiaAge=InertiaDuration=0.f; InertiaVelZ=0.0;
    ReverseInputAge=ReverseCooldownLeft=BrakeAge=0.f;
    ResumeRateRampAge=1.f;
    Position=Pawn->GetActorLocation();
    PrevPosZ=GetActorTransform().InverseTransformPosition(Position).Z; CurrentVelZ=0.0;
    Body->AddTickPrerequisiteActor(this);
    auto* Move=Pawn->GetCharacterMovement(); bOrient=Move->bOrientRotationToMovement; bYaw=Pawn->bUseControllerRotationYaw;
    PC->SetIgnoreMoveInput(true); Pawn->StopJumping(); Pawn->ResetJumpState(); Pawn->ConsumeMovementInputVector();
    Move->StopMovementImmediately(); Move->DisableMovement(); Move->bOrientRotationToMovement=false;
    Pawn->bUseControllerRotationYaw=false;
    auto* Capsule=Pawn->GetCapsuleComponent(); SavedCollision=Capsule->GetCollisionEnabled(); Capsule->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    if(auto* Arm=Pawn->FindComponentByClass<USpringArmComponent>())
    {
        if(TransitionArm.Get()!=Arm)
        {
            if(TransitionArm.IsValid())
            {
                TransitionArm->SocketOffset=SavedSocket; TransitionArm->TargetArmLength=SavedArmLength;
                TransitionArm->CameraLagMaxDistance=SavedLagLimit; TransitionArm->RemoveTickPrerequisiteActor(this);
            }
            SavedSocket=Arm->SocketOffset; SavedArmLength=Arm->TargetArmLength;
            SavedLagLimit=Arm->CameraLagMaxDistance; bSavedLocationLag=Arm->bEnableCameraLag; TransitionArm=Arm;
        }
        if(auto* Camera=Pawn->FindComponentByClass<USoulZiplineCamera>())
        {
            bCameraWasTicking=Camera->IsComponentTickEnabled();Camera->SetComponentTickEnabled(false);
        }
        // Keep generous camera lag ceiling (matching SoulZiplineCamera) so 1033 cm/s leaps never slam into a hard clamp wall.
        Arm->CameraLagMaxDistance=300.f;
        Arm->AddTickPrerequisiteActor(this);
    }
    Emit(TEXT("Attach")); BeginAction(Entry);
    EvaluatePosition(); EvaluateRoutePose(); SetHandAndFootContacts();
}
void ASoulLadder::ReadClimbInput()
{
    auto* PC=Controller.Get(); if(!PC)return;
    if(Rider && PC->GetPawn()!=Rider){Release();return;}
    if(Rider && Rider->bPressedJump){Rider->StopJumping();Rider->ResetJumpState();}
    const float Stick=PC->GetInputAnalogKeyState(EKeys::Gamepad_LeftY);
    const float Key=float(PC->IsInputKeyDown(EKeys::W)||PC->IsInputKeyDown(EKeys::Up))-float(PC->IsInputKeyDown(EKeys::S)||PC->IsInputKeyDown(EKeys::Down));
    Axis=FMath::Clamp(Key+FMath::Sign(Stick)*FMath::Max(0.f,(FMath::Abs(Stick)-.15f)/.85f),-1.f,1.f);
    if(FMath::Abs(Stick)>.15f || PC->IsInputKeyDown(EKeys::Gamepad_FaceButton_Bottom)) bPad=true;
    if(Key!=0 || PC->IsInputKeyDown(EKeys::SpaceBar)) bPad=false;
    if(Rider && bCanCancel && bExiting)
    {
        const bool Movement=Axis!=0 || PC->IsInputKeyDown(EKeys::A) || PC->IsInputKeyDown(EKeys::D) ||
            FMath::Abs(PC->GetInputAnalogKeyState(EKeys::Gamepad_LeftX))>.15f;
        const double Foot=Rider->GetActorLocation().Z-Rider->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
        if(Movement && FMath::Abs(Foot-Deck(!bDescending).Z)<5.)bAtBoundary=true;
    }
}
const FLadderTimeline* ASoulLadder::FindActiveTimeline() const
{
    return ActiveAction ? &ActiveAction->Timeline : (PhaseChooser ? nullptr : Timelines.Find(TimelineName));
}

const ULadderActionAsset* ASoulLadder::EvaluatePhaseChooser(const FLadderChooserContext& Context) const
{
    return ULadderActionAsset::Choose(PhaseChooser, Context);
}

ASoulLadder::FSelectedPhase ASoulLadder::SelectPhase(ELadderQueryPhase Phase, bool Down) const
{
    FSelectedPhase Result;
    if (PhaseChooser)
    {
        FLadderChooserContext Context = RideContext;
        Context.QueryPhase = Phase;
        Context.bDescending = Down;
        Result.Action = EvaluatePhaseChooser(Context);
        if (!Result.Action) return Result;
        Result.Track = &Result.Action->Timeline;
        Result.Name = Result.Action->ActionId;
        Result.Role = Result.Action->Role;
        Result.Band = Result.Action->Band;
        Result.DisplayClip = Result.Action->Clip;
        return Result;
    }

    // Unmigrated levels still store phases and Manny display clips on the actor.
    if (Phase != ELadderQueryPhase::Entry)
    {
        struct FLegacyPhase { FName Name; ELadderActionRole Role; ELadderBand Band; };
        static const FLegacyPhase Loops[] = {
            {TEXT("Loop_Up_1"), ELadderActionRole::UpLoop, ELadderBand::Rungs},
            {TEXT("Loop_Down_1"), ELadderActionRole::DownLoop, ELadderBand::Rungs}
        };
        static const FLegacyPhase Exits[] = {
            {TEXT("End_Up_1"), ELadderActionRole::TopExit, ELadderBand::TopTransfer},
            {TEXT("End_Down_1"), ELadderActionRole::BottomExit, ELadderBand::BottomTransfer}
        };
        const FLegacyPhase& Legacy = Phase == ELadderQueryPhase::Loop ? Loops[Down] : Exits[Down];
        Result.Name = Legacy.Name;
        Result.Role = Legacy.Role;
        Result.Band = Legacy.Band;
    }
    else
    {
        Result.Role = Down ? ELadderActionRole::TopEntry : ELadderActionRole::BottomEntry;
        Result.Band = Down ? ELadderBand::TopTransfer : ELadderBand::BottomTransfer;
        if (Down) Result.Name = RideContext.bAlternateVariant ? TEXT("Start_Top_02") : TEXT("Start_Top");
        else if (RideContext.ApproachX <= 0.f) Result.Name = TEXT("Start_BottomFront");
        else
        {
            const bool Run = RideContext.ApproachX > 80.f || RideContext.Speed2D > 160.f;
            Result.Name = RideContext.ApproachY >= 0.f
                ? (Run ? TEXT("Start_BottomBack_Left_Run") : TEXT("Start_BottomBack_Left"))
                : (Run ? TEXT("Start_BottomBack_Right_Run") : TEXT("Start_BottomBack_Right"));
        }
    }
    Result.Track = Timelines.Find(Result.Name);
    if (Result.Track) Result.DisplayClip = MannyClips.FindRef(Result.Track->Clip);
    return Result;
}

FVector ASoulLadder::RootTravel(float T) const
{
    const auto& Track=*FindActiveTimeline();
    const auto* Source=Track.Source.Get();
    const FVector Root=Source->ExtractRootTrackTransform(FAnimExtractContext(double(T)),nullptr).GetLocation();
    return GetActorTransform().TransformVectorNoScale(FRotator(0,-90,0).RotateVector(Root-CachedRootStart));
}

void ASoulLadder::StopSlide()
{
    if(SlideAudio){SlideAudio->Stop();SlideAudio=nullptr;}
    if(Controller.IsValid())Controller->ClientStopForceFeedback(nullptr,TEXT("LadderSlide"));
}

void ASoulLadder::DispatchEvents(float From,float To)
{
    const auto Dispatch = [this](FName Name)
    {
        if(Name==TEXT("CharacterState.SpecialMove.Interrupt.Cancel"))bCanCancel=true;
        if(Name==TEXT("SFX_Footsteps_Hun_Slide_Stair_Stop"))StopSlide();
        if(Name==TEXT("SFX_Footsteps_Hun_Slide_Stair"))
        {
            if(!SlideAudio && Sounds.FindRef(Name))SlideAudio=UGameplayStatics::SpawnSoundAttached(Sounds.FindRef(Name),Body);
            Emit(Name);
        }
        else Emit(Name,Name);
        if(auto* Effect=Feedback.FindRef(Name).Get(); Effect && Controller.IsValid())
        {
            FForceFeedbackParameters P;
            P.bLooping=Name==TEXT("FFE_DownSlider_Loop");
            P.Tag=P.bLooping ? FName(TEXT("LadderSlide")) : Name;
            Controller->ClientPlayForceFeedback(Effect,P);
        }
        if(Name==TEXT("Collision.Block"))Rider->GetCapsuleComponent()->SetCollisionEnabled(SavedCollision);
        if(Name==TEXT("EndAbility"))bAtBoundary=true;
    };
    const FLadderTimeline& Track = *FindActiveTimeline();
    for (const auto& Event : Track.Events)
        if (Event.Time > From && Event.Time <= To) Dispatch(Event.Name);
    FAnimNotifyContext Context;
    Track.Source->GetAnimNotifiesFromDeltaPositions(From, To, Context);
    for (const auto& Ref : Context.ActiveNotifies)
        if (const FAnimNotifyEvent* Event = Ref.GetNotify())
            if (const auto* Notify = Cast<UAnimNotify_LadderEvent>(Event->Notify)) Dispatch(Notify->EventName);
}

const TArray<FLadderMotionKey>& ASoulLadder::MotionKeys(const FLadderTimeline& Track) const
{
    return bReface && !Track.RefaceMotion.IsEmpty() ? Track.RefaceMotion : Track.Motion;
}

void ASoulLadder::BeginAction(const FSelectedPhase& Selected, float Cursor, float Blend, bool bResume)
{
    if (!PhaseChooser)
    {
        BeginTimeline(Selected, Cursor, Blend, bResume);
        return;
    }
    check(Selected.Action);
    StartPhase(Selected, Cursor, Blend, bResume);
}

void ASoulLadder::BeginTimeline(const FSelectedPhase& Selected, float Cursor, float Blend, bool bResume)
{
    check(!PhaseChooser);
    StartPhase(Selected, Cursor, Blend, bResume);
}

void ASoulLadder::StartPhase(const FSelectedPhase& Selected, float OverrideStartCursor, float OverrideBlendIn, bool bResume)
{
    const FName Name = Selected.Name;
    const ELadderBand Next = Selected.Band;
    if(SlideAudio && (Next!=ELadderBand::Rungs || !bDescending || Selected.Role != ELadderActionRole::DownLoop)) StopSlide();
    const bool Repeat=Band==ELadderBand::Rungs && Next==Band && TimelineName==Name && OverrideStartCursor<0.f;
    if(!Repeat && !TimelineName.IsNone())
    {
        if(bBrakingFromDown)
            PriorClipRate=0.01f;
        else if(const auto* PrevTrack=FindActiveTimeline())
            PriorClipRate=FMath::Max(.01f,PrevTrack->Rate.GetRichCurveConst()->Eval(SourceTime,1.f));
        else
            PriorClipRate=1.f;
    }
    PriorClip=Repeat ? nullptr : Anim->Primary.Get(); PriorClipTime=Anim->PrimaryTime;
    PhaseOrigin=Position;
    GroundRotation=Rider->GetActorQuat();
    ActiveAction = Selected.Action;
    LegacyRole = Selected.Role;
    ActiveClip = Selected.DisplayClip;
    const auto& Track = *Selected.Track;
    const float StartTime=(OverrideStartCursor>=0.f) ? OverrideStartCursor : Track.StartCursor;
    CachedEntryCursor=StartTime;
    CachedRootStart=Track.Source ? Track.Source->ExtractRootTrackTransform(FAnimExtractContext(double(StartTime)),nullptr).GetLocation() : FVector::ZeroVector;
    bCanCancel=false;
    if(Repeat)
    {
        if(InertiaDuration>0.f && InertiaAge<InertiaDuration)
        {
            const double U=FMath::Clamp(double(InertiaAge)/double(InertiaDuration),0.0,1.0);
            InertiaVelZ*=(1.0-FMath::SmoothStep(0.0,1.0,U));
            InertiaDuration-=InertiaAge;
            InertiaAge=0.f;
            if(InertiaDuration<0.02f){InertiaDuration=0.f;InertiaVelZ=0.0;}
        }
        else{InertiaDuration=0.f;InertiaAge=0.f;InertiaVelZ=0.0;}
    }
    else
    {
        InertiaDuration=0.f; InertiaAge=0.f; InertiaVelZ=0.0;
        if(Selected.Role != ELadderActionRole::DownLoop) bReversingToDown=false;
        bBrakingFromDown=false;
        BrakeXYDelta=FVector::ZeroVector;
        ResumeRateRampAge=1.f;
    }
    ActiveLeaps.Reset();
    if (Selected.Role != ELadderActionRole::UpLoop && Next != ELadderBand::BottomTransfer && !bReversingToDown)
        LatchedLeftRung = -1;
    bReface=!Track.RefaceMotion.IsEmpty() && FMath::Abs(FMath::FindDeltaAngleDegrees(GetActorRotation().Yaw,GroundRotation.Rotator().Yaw))<90.;
    ActiveBlendIn=(OverrideBlendIn>=0.f) ? OverrideBlendIn : Track.BlendIn;
    Band=Next; TimelineName=Name; SourceTime=StartTime; BlendAge=Repeat?ActiveBlendIn:0.f;

    if (Selected.Role == ELadderActionRole::BottomEntry)
    {
        const int32 MaxRung = FMath::Max(4, FMath::RoundToInt((LandingHeight-25.f)/float(LadderRungPitch))) - 1;
        const double MeshRelZ = Rider->GetMesh()->GetRelativeLocation().Z;
        const double EndPalmOff = ContactStyle.EndPalmZOffset + MeshRelZ;
        const double PalmTargetZOff = ContactStyle.PalmTargetZOff;
        const auto& EntryKeys=MotionKeys(Track);
        if(EntryKeys.Num()>=2)
        {
            const float Half=Rider->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
            const double StiltLift=FMath::Max(0.0,(double(Half)+MeshRelZ)-1.0);
            const double EntryAlignZ=(FMath::RoundToDouble(StiltLift/LadderRungPitch)*LadderRungPitch-StiltLift)*FMath::SmoothStep(15.0,80.0,double(EntryKeys.Last().Center.Z));
            const double EndCapZ=EntryKeys.Last().Center.Z+Half+2.0+EntryAlignZ;
            LatchedLeftRung=FMath::Clamp(FMath::RoundToInt((EndCapZ+EndPalmOff-(RungBaseZ+PalmTargetZOff))/LadderRungPitch),0,MaxRung);
        }
    }
    if (Selected.Role == ELadderActionRole::UpLoop) BuildLeapPlan(Track, StartTime);
    if (bResume)
    {
        PriorClip = nullptr;
        BlendAge = ActiveBlendIn;
        ResumeRateRampAge = 0.f;
        ResumeRateRampDuration = 0.18f;
        return;
    }

    const FRotator View=Controller->GetControlRotation();
    CameraBaseYaw=LastCameraYaw=View.Yaw; CameraBasePitch=LastCameraPitch=View.Pitch;
    CameraYawTravel=FMath::FindDeltaAngleDegrees(CameraBaseYaw,GetActorRotation().Yaw+Track.CameraYaw);
    Emit(Name); DispatchEvents(-1,0);
}

void ASoulLadder::BuildLeapPlan(const FLadderTimeline& Track, float StartTime)
{
    const double CapsuleStart = GetActorTransform().InverseTransformPosition(PhaseOrigin).Z;
    const double MeshZ = Rider->GetMesh()->GetRelativeLocation().Z;
    const double FirstTarget = RungBaseZ + ContactStyle.PalmTargetZOff;
    const int32 MaxRung = FMath::Max(4, FMath::RoundToInt((LandingHeight-25.f)/float(LadderRungPitch))) - 1;
    double CumulativeDeltaZ = 0.;
    bool HasPriorCatch[2]{};
    // Notifies are serialized in start-time order. Each warp adds only the correction
    // still needed after earlier landings, measured against the unwarped root track.
    for (const FAnimNotifyEvent& Event : Track.Source->Notifies)
    {
        const auto* Warp = Cast<UAnimNotifyState_LadderLeapWarp>(Event.NotifyStateClass);
        if (!Warp || (Warp->HandSide != 0 && Warp->HandSide != 1)) continue;
        const bool Upcoming = StartTime < Warp->EntryCutoffTime;
        const double PalmOffset = MeshZ + (Warp->bUseMidPalmOffset ? ContactStyle.MidPalmZOffset : ContactStyle.EndPalmZOffset);
        const double RawZ = CapsuleStart + (Upcoming ?
            GetActorTransform().InverseTransformVectorNoScale(RootTravel(Warp->CatchSampleTime)).Z : 0.);
        const int32 Rung = FMath::Clamp(FMath::RoundToInt((RawZ + PalmOffset - FirstTarget)/LadderRungPitch), 0, MaxRung);
        const double Limit = FMath::Max(0.f, Warp->MaxWarpCm);
        const double TotalTargetDeltaZ = Upcoming ?
            FMath::Clamp(FirstTarget + Rung*LadderRungPitch - PalmOffset - RawZ, -Limit, Limit) : CumulativeDeltaZ;
        // Without an explicit switch, keep the previous same-hand target until the new leap starts.
        const float SwitchTime = Warp->HintSwitchTime >= 0.f || !HasPriorCatch[Warp->HandSide]
            ? Warp->HintSwitchTime : Event.GetTime();
        HasPriorCatch[Warp->HandSide] = true;
        ActiveLeaps.Add({Event.GetTime(), Event.EndLink.GetTime(), SwitchTime, Warp->LatchTime,
            Warp->HandSide, Rung, TotalTargetDeltaZ - CumulativeDeltaZ});
        CumulativeDeltaZ = TotalTargetDeltaZ;
    }
}

int32 ASoulLadder::LeapHint(int32 Side, float Cursor, int32 Default) const
{
    for (const FLadderLeapPlan& Leap : ActiveLeaps)
        if (Leap.HandSide == Side && Cursor >= Leap.HintSwitchTime) Default = Leap.Rung;
    return Default;
}

bool ASoulLadder::IsInReverseGrabWindow(float PrevT, float CurT) const
{
    const UAnimSequence* Source = FindActiveTimeline()->Source;
    bool HasWindows = false;
    for (const FAnimNotifyEvent& Event : Source->Notifies)
    {
        if (const auto* Window = Cast<UAnimNotifyState_LadderAllowReverse>(Event.NotifyStateClass))
        {
            HasWindows = true;
            if ((CurT >= Event.GetTime() && CurT <= Event.EndLink.GetTime()) ||
                (Window->TriggerTime >= 0.f && PrevT < Window->TriggerTime && CurT >= Window->TriggerTime)) return true;
        }
    }
    if (HasWindows) return false;
    bool HasCurves = false;
    for (const FName Curve : {FName(TEXT("IK_Hand_L")), FName(TEXT("IK_Hand_R"))})
    {
        if (!Source->HasCurveData(Curve, false)) continue;
        HasCurves = true;
        if (Source->EvaluateCurveData(Curve, FAnimExtractContext(double(CurT))) >= 0.95f) return true;
    }
    return !HasCurves;
}

void ASoulLadder::StartReverseToDown()
{
    if (!Rider) return;
    const auto Loop = SelectPhase(ELadderQueryPhase::Loop, true);
    const auto Exit = SelectPhase(ELadderQueryPhase::Exit, true);
    if (!Loop.IsValid() || !Exit.IsValid()) return;
    const double StartVelZ=CurrentVelZ;
    const int32 SavedLeft=LatchedLeftRung, SavedMid=LeapHint(1, SourceTime, -1);
    bBrakingFromDown=false; bPendingUpReverse=false;
    ReverseInputAge=0.f;
    ReverseCooldownLeft=ReverseCooldown;

    EvaluateRoutePose();
    bDescending=true;
    if(HeightOnLadder<=DistanceToEnd-45.0)
    {
        bExiting=true;
        bReversingToDown=false;
        BeginAction(Exit,-1.f,0.25f);
        return;
    }

    // Compute Down_Fast's initial vertical velocity so our C2 inertia layer starts smoothly at StartVelZ.
    double DownVel0=-700.0;
    const auto& DownTrack=*Loop.Track;
    if(DownTrack.Source)
    {
        const FVector R0=DownTrack.Source->ExtractRootTrackTransform(FAnimExtractContext(0.0),nullptr).GetLocation();
        const FVector R1=DownTrack.Source->ExtractRootTrackTransform(FAnimExtractContext(0.05),nullptr).GetLocation();
        const float Rate0=FMath::Max(.01f,DownTrack.Rate.GetRichCurveConst()->Eval(0.f,1.f));
        DownVel0=(R1.Z-R0.Z)/0.05*double(Rate0);
    }
    bReversingToDown=true;
    BeginAction(Loop,0.f,0.28f);
    LatchedLeftRung=SavedLeft; HandoffRightRung=SavedMid;
    InertiaDuration=0.24f; InertiaAge=0.f;
    InertiaVelZ=StartVelZ-DownVel0;
}

void ASoulLadder::StartBrakeFromDown()
{
    if (!Rider) return;
    const auto Loop = SelectPhase(ELadderQueryPhase::Loop, false);
    const auto Exit = SelectPhase(ELadderQueryPhase::Exit, false);
    if (!Loop.IsValid() || !Exit.IsValid()) return;
    StopSlide();
    Emit(TEXT("SFX_Footsteps_Hun_Slide_Stair_Stop"),TEXT("SFX_Footsteps_Hun_Slide_Stair_Stop"));

    const float Half=Rider->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
    const double StiltLift=FMath::Max(0.0,(double(Half)+Rider->GetMesh()->GetRelativeLocation().Z)-1.0);
    const bool bNearTop=(HeightOnLadder>=LandingHeight-DistanceToEnd-StiltLift);
    if(bNearTop)
    {
        EvaluateRoutePose();
        bDescending=false; bExiting=true; bReversingToDown=false;
        bBrakingFromDown=false; BrakeXYDelta=FVector::ZeroVector;
        ReverseInputAge=0.f; ReverseCooldownLeft=ReverseCooldown;
        BeginAction(Exit,-1.f,0.24f);
        return;
    }

    const double StartVelZ=FMath::Min(CurrentVelZ,-120.0);
    const double CapStartZ=GetActorTransform().InverseTransformPosition(Position).Z;
    const double MinSafeCapZ=(DistanceToEnd-40.0)+double(Half)+2.0;
    const double MaxSafeCapZ=(LandingHeight-DistanceToEnd-StiltLift+20.0)+double(Half)+2.0;
    // Smooth C2 slide deceleration into climb-up reversal (scaled safely near the bottom deck).
    const double AvailDist=FMath::Max(60.0,CapStartZ-MinSafeCapZ);
    const double MaxSafeBrakeT=2.0*AvailDist/FMath::Max(160.0,FMath::Abs(StartVelZ));
    const float BrakeT=FMath::Clamp(float(FMath::Min(double(DownBrakeDuration),MaxSafeBrakeT)),0.20f,DownBrakeDuration);
    const double EstStopCapZ=FMath::Clamp(CapStartZ+0.5*StartVelZ*double(BrakeT),MinSafeCapZ,MaxSafeCapZ);

    const int32 RungCount=FMath::Max(4,FMath::RoundToInt((LandingHeight-25.f)/float(LadderRungPitch)));
    const double PalmTargetZOff=ContactStyle.PalmTargetZOff;
    const double MeshRelZ=Rider->GetMesh()->GetRelativeLocation().Z;
    const double MidPalmOff=ContactStyle.MidPalmZOffset+MeshRelZ;
    const int32 BrakeRung=FMath::Clamp(FMath::RoundToInt((EstStopCapZ+MidPalmOff-(RungBaseZ+PalmTargetZOff))/LadderRungPitch),2,RungCount-2);
    const double DesiredStopCapZ=FMath::Clamp(RungBaseZ+BrakeRung*LadderRungPitch+PalmTargetZOff-MidPalmOff,MinSafeCapZ,MaxSafeCapZ);
    const double DeltaCapZ=DesiredStopCapZ-CapStartZ;
    const FVector LocalStart=GetActorTransform().InverseTransformPosition(Position);
    const FVector LocalXYFix(BodyX-LocalStart.X,-2.0-LocalStart.Y,0.0);
    const FVector WorldXYFix=GetActorTransform().TransformVectorNoScale(LocalXYFix);

    EvaluateRoutePose();
    bDescending=false; bReversingToDown=false;
    const FAnimSyncMarker* Catch = Loop.Track->Source->AuthoredSyncMarkers.FindByPredicate(
        [](const FAnimSyncMarker& Marker) { return Marker.MarkerName == TEXT("Ladder_BrakeCatch"); });
    BeginAction(Loop, Catch ? Catch->Time : 0.60f, BrakeT);
    bBrakingFromDown=true;
    BrakeAge=0.f; BrakeDuration=BrakeT;
    BrakeXYDelta=WorldXYFix;
    HandoffRightRung=BrakeRung;
    InertiaDuration=BrakeT; InertiaAge=0.f;
    InertiaVelZ=2.0*DeltaCapZ/double(BrakeT);
}

void ASoulLadder::ResumeUpFromBrake()
{
    if (!Rider) return;
    const auto Loop = SelectPhase(ELadderQueryPhase::Loop, false);
    const auto Exit = SelectPhase(ELadderQueryPhase::Exit, false);
    if (!Loop.IsValid() || !Exit.IsValid()) return;
    bBrakingFromDown=false; bPendingUpReverse=false;
    InertiaDuration=0.f; InertiaAge=0.f; InertiaVelZ=0.0;

    const float Half=Rider->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
    const double StiltLift=FMath::Max(0.0,(double(Half)+Rider->GetMesh()->GetRelativeLocation().Z)-1.0);
    if(HeightOnLadder>=LandingHeight-DistanceToEnd-StiltLift)
    {
        EvaluateRoutePose();
        bDescending=false; bExiting=true;
        BeginAction(Exit,-1.f,0.24f);
        return;
    }

    const float ResumeTime = FMath::Clamp(SourceTime, 0.f, FMath::Max(0.f, Loop.Track->Duration-0.02f));
    BeginAction(Loop, ResumeTime, -1.f, true);
    // Keep the braking hand on the actual caught rung when the root origin moves to the stop.
    for (int32 Index = ActiveLeaps.Num() - 1; Index >= 0; --Index)
    {
        auto& Leap = ActiveLeaps[Index];
        if (Leap.HandSide == 1 && Leap.HintSwitchTime <= ResumeTime)
        {
            Leap.Rung = HandoffRightRung;
            break;
        }
    }
    Emit(TEXT("LadderResumeUp"));
}

void ASoulLadder::EvaluatePosition()
{
    const auto& Track=*FindActiveTimeline();
    const auto& Keys=MotionKeys(Track);
    if(Keys.Num()>=2)
    {
        const auto Key=SampleMotion(Keys,SourceTime);
        const float Half=Rider->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
        const double StiltLift=FMath::Max(0.0,(double(Half)+Rider->GetMesh()->GetRelativeLocation().Z)-1.0);
        const bool bTopExit=GetRole() == ELadderActionRole::TopExit;
        const bool bBottomEntry=GetRole() == ELadderActionRole::BottomEntry;
        const double BottomEntryPhaseZ=bBottomEntry ? (FMath::RoundToDouble(StiltLift/LadderRungPitch)*LadderRungPitch-StiltLift) : 0.0;
        const auto ToWorld=[&](FVector P)
        {
            const double EntryAlignZ=bBottomEntry ? BottomEntryPhaseZ*FMath::SmoothStep(15.0,80.0,double(P.Z)) : 0.0;
            P.Z+=Half+2.-(bTopExit ? StiltLift : 0.0)+EntryAlignZ;
            if(Band==ELadderBand::TopTransfer) P.Z+=LandingHeight-CaptureHeight;
            return GetActorTransform().TransformPosition(P);
        };
        const float Clock=FMath::Max(0.f,SourceTime-Keys[0].Cursor);
        const float Align=Track.ApproachWarpEnd>Track.ApproachWarpStart ?
            FMath::SmoothStep(Track.ApproachWarpStart,Track.ApproachWarpEnd,SourceTime) :
            FMath::SmoothStep(0.f,FMath::Max(.01f,Track.WarpEnd-Keys[0].Cursor),Clock);
        Position=ToWorld(Key.Center)+(PhaseOrigin-ToWorld(Keys[0].Center))*(1.f-Align);
        if(bExiting)
        {
            const FVector Landing=Deck(!bDescending)+FVector::UpVector*(Half+2);
            Position+=(Landing-ToWorld(Keys.Last().Center))*FMath::SmoothStep(Track.WarpStart,Track.WarpEnd,SourceTime);
        }
    }
    else
    {
        if(bBrakingFromDown)
        {
            Position=PhaseOrigin;
            if(BrakeDuration>0.f)
                Position+=BrakeXYDelta*FMath::SmoothStep(0.f,BrakeDuration,BrakeAge);
        }
        else
        {
            Position=PhaseOrigin+RootTravel(SourceTime);
            if(GetRole() == ELadderActionRole::UpLoop)
            {
                double MicroZ = 0.;
                for (const auto& Leap : ActiveLeaps)
                    MicroZ += Leap.IncrementalDeltaZ * FMath::SmoothStep(Leap.Start, Leap.End, SourceTime);
                Position+=GetActorUpVector()*MicroZ;
            }
        }
        if(InertiaDuration>0.f)
        {
            const double U=FMath::Clamp(double(InertiaAge)/double(InertiaDuration),0.0,1.0);
            const double CoastZ=InertiaVelZ*double(InertiaDuration)*(U-U*U*U+0.5*U*U*U*U);
            Position+=GetActorUpVector()*CoastZ;
        }
    }
    if(Keys.IsEmpty() && Band!=ELadderBand::Rungs)
    {
        const FVector End=PhaseOrigin+RootTravel(Track.Duration);
        FVector Destination;
        if(bExiting)
        {
            Destination=Deck(!bDescending)+FVector::UpVector*(Rider->GetCapsuleComponent()->GetScaledCapsuleHalfHeight()+2);
        }
        else
        {
            FVector Local=GetActorTransform().InverseTransformPosition(End);
            Local.X=BodyX; Local.Y=-2.0;
            Destination=GetActorTransform().TransformPosition(Local);
        }
        Position+=(Destination-End)*FMath::SmoothStep(Track.WarpStart,Track.WarpEnd,SourceTime);
    }
    HeightOnLadder=GetActorTransform().InverseTransformPosition(Position).Z-Rider->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
}

void ASoulLadder::AdvanceClimbDistance(float Dt)
{
    if(!Rider)return;
    const float OrigDt=Dt;
    if(ReverseCooldownLeft>0.f) ReverseCooldownLeft=FMath::Max(0.f,ReverseCooldownLeft-Dt);

    const auto UpdateVelocity=[&]()
    {
        const double NewPosZ=GetActorTransform().InverseTransformPosition(Position).Z;
        if(OrigDt>UE_SMALL_NUMBER) CurrentVelZ=(NewPosZ-PrevPosZ)/double(OrigDt);
        PrevPosZ=NewPosZ;
    };

    // Pre-buffer reverse input during entry transfers so it activates smoothly once on the rungs.
    if(bAllowMidClimbReverse && !bExiting && Band!=ELadderBand::Rungs)
    {
        const bool bReverseKey=(!bDescending && Axis<-ReverseInputThreshold) || (bDescending && Axis>ReverseInputThreshold);
        if(bReverseKey) ReverseInputAge=FMath::Min(ReverseInputAge+Dt,ReverseDebounceTime+0.1f);
        else ReverseInputAge=0.f;
    }

    // Handle active mid-climb directional reversal (hold opposite vertical input >= ReverseDebounceTime).
    if(bAllowMidClimbReverse && !bExiting && Band==ELadderBand::Rungs)
    {
        if(bBrakingFromDown)
        {
            BrakeAge+=Dt; BlendAge+=Dt; InertiaAge+=Dt;
            SourceTime=CachedEntryCursor;
            EvaluatePosition();
            if(HeightOnLadder<=DistanceToEnd-45.0)
            {
                EvaluateRoutePose();
                bDescending=true; bExiting=true; bBrakingFromDown=false;
                const auto Selected = SelectPhase(ELadderQueryPhase::Exit, true);
                if (!Selected.IsValid()) { Release(); return; }
                BeginAction(Selected,-1.f,0.22f);
                UpdateVelocity(); return;
            }
            if(BrakeAge>=BrakeDuration)
            {
                InertiaDuration=0.f; InertiaAge=0.f; InertiaVelZ=0.0;
                PhaseOrigin=Position; CurrentVelZ=0.0;
                bBrakingFromDown=false;
                ReverseCooldownLeft=ReverseCooldown;
                ReverseInputAge=0.f;
                ResumeUpFromBrake();
            }
            UpdateVelocity();
            return;
        }

        if(bDescending)
        {
            if(ReverseCooldownLeft<=0.f)
            {
                if(Axis>ReverseInputThreshold)
                {
                    ReverseInputAge+=Dt;
                    if(ReverseInputAge>=ReverseDebounceTime && HeightOnLadder>DistanceToEnd-40.0)
                    {
                        StartBrakeFromDown();
                        UpdateVelocity(); return;
                    }
                }
                else
                {
                    ReverseInputAge=0.f;
                }
            }
        }
        else
        {
            if(ReverseCooldownLeft<=0.f)
            {
                if(Axis<-ReverseInputThreshold)
                {
                    ReverseInputAge+=Dt;
                    if(ReverseInputAge>=ReverseDebounceTime) bPendingUpReverse=true;
                }
                else
                {
                    ReverseInputAge=0.f;
                    if(Axis>ReverseInputThreshold && bPendingUpReverse)
                        bPendingUpReverse=false;
                }
            }
        }
    }

    if(bAllowMidClimbReverse && !bExiting && Band==ELadderBand::Rungs && !bDescending && bPendingUpReverse)
    {
        if(IsInReverseGrabWindow(SourceTime,SourceTime))
        {
            StartReverseToDown(); UpdateVelocity(); return;
        }
    }

    // Step cleanly using variable rate accuracy without unnecessary 240Hz redundant EvaluatePosition calls.
    while(Dt>UE_SMALL_NUMBER && !bAtBoundary)
    {
        const auto& Track=*FindActiveTimeline();
        const auto* RateCurve=Track.Rate.GetRichCurveConst();
        float Rate=FMath::Max(.01f,RateCurve->Eval(SourceTime,1.f));
        if(ResumeRateRampAge<ResumeRateRampDuration && !bDescending && Band==ELadderBand::Rungs)
        {
            const float RampAlpha=FMath::SmoothStep(0.f,FMath::Max(0.01f,ResumeRateRampDuration),ResumeRateRampAge);
            Rate*=FMath::Lerp(0.30f,1.0f,RampAlpha);
        }
        const float Old=SourceTime;
        const bool HasRateCurve=(RateCurve && RateCurve->GetNumKeys()>1) || (ResumeRateRampAge<ResumeRateRampDuration);
        const float MaxStep=HasRateCurve ? (1.f/120.f) : Dt;
        float Wall=FMath::Min3(Dt,MaxStep,(Track.Duration-Old)/Rate);
        SourceTime=FMath::Min(Track.Duration,Old+Wall*Rate);
        if(Track.Duration-SourceTime<1.e-5f)SourceTime=Track.Duration;
        if(ResumeRateRampAge<ResumeRateRampDuration)
            ResumeRateRampAge=FMath::Min(ResumeRateRampDuration,ResumeRateRampAge+Wall);
        if(InertiaDuration>0.f)
        {
            InertiaAge+=Wall;
            if(InertiaAge>=InertiaDuration){InertiaAge=InertiaDuration;}
        }
        EvaluatePosition();
        const float RiderHalf=Rider->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
        const double StiltLift=FMath::Max(0.0,(double(RiderHalf)+Rider->GetMesh()->GetRelativeLocation().Z)-1.0);
        const double Threshold=bDescending ? (DistanceToEnd-45.) : (LandingHeight-DistanceToEnd-StiltLift);
        const bool Reached=Band==ELadderBand::Rungs && (bDescending ? HeightOnLadder<=Threshold : HeightOnLadder>=Threshold);
        if(Reached)
        {
            float Lo=Old,Hi=SourceTime;
            for(int I=0;I<10;++I)
            {
                SourceTime=(Lo+Hi)*.5f;EvaluatePosition();
                if(bDescending ? HeightOnLadder<=Threshold : HeightOnLadder>=Threshold)Hi=SourceTime;else Lo=SourceTime;
            }
            SourceTime=Hi;EvaluatePosition();Wall=(Hi-Old)/Rate;
        }
        Dt-=Wall;BlendAge+=Wall;
        DispatchEvents(Old,SourceTime);
        if(bAtBoundary)break;
        if(Reached)
        {
            EvaluateRoutePose();
            bExiting=true;
            const auto Selected = SelectPhase(ELadderQueryPhase::Exit, bDescending);
            if (!Selected.IsValid()) { Release(); return; }
            BeginAction(Selected);
        }
        else
        {
            if(bAllowMidClimbReverse && !bExiting && Band==ELadderBand::Rungs && !bDescending && bPendingUpReverse)
            {
                if(IsInReverseGrabWindow(Old,SourceTime))
                {
                    StartReverseToDown();
                    break;
                }
            }
            if(SourceTime>=Track.Duration)
            {
                if(bExiting){bAtBoundary=true;break;}
                EvaluateRoutePose();
                const auto Selected = SelectPhase(ELadderQueryPhase::Loop, bDescending);
                if (!Selected.IsValid()) { Release(); return; }
                BeginAction(Selected);
                // If reverse input was pre-buffered during BottomTransfer / TopTransfer, evaluate cleanly on Rungs entry.
                if(bAllowMidClimbReverse && ReverseInputAge>=ReverseDebounceTime && ReverseCooldownLeft<=0.f)
                {
                    if(!bDescending && Axis<-ReverseInputThreshold)
                    {
                        bPendingUpReverse = true;
                        if (IsInReverseGrabWindow(SourceTime, SourceTime)) { StartReverseToDown(); break; }
                    }
                    if(bDescending && Axis>ReverseInputThreshold && HeightOnLadder>DistanceToEnd-40.0)
                    {
                        StartBrakeFromDown(); break;
                    }
                }
            }
        }
    }
    UpdateVelocity();
}

void ASoulLadder::EvaluateRoutePose()
{
    if(!Rider)return;
    const auto& Track=*FindActiveTimeline();
    Anim->Primary=ActiveClip; Anim->PrimaryTime=SourceTime;
    Anim->Secondary=PriorClip;
    Anim->SecondaryTime=PriorClip ? FMath::Min(PriorClipTime+BlendAge*PriorClipRate,PriorClip->GetPlayLength()) : 0.f;
    const float Incoming=ActiveBlendIn>0 ? FAlphaBlend::AlphaToBlendOption(FMath::Clamp(BlendAge/ActiveBlendIn,0.f,1.f),Track.InShape,nullptr) : 1.f;
    Anim->SecondaryWeight=PriorClip ? 1-Incoming : 0;
    Anim->PoseWeight=PriorClip ? 1 : Incoming;
    FQuat Rotation=GetActorQuat();
    const auto& Motion=MotionKeys(Track);
    if(!bExiting && Motion.Num()>=2)
    {
        const float Clock=FMath::Max(0.f,SourceTime-Track.StartCursor);
        const double Correction=FMath::FindDeltaAngleDegrees(double(Motion[0].Facing)+GetActorRotation().Yaw,GroundRotation.Rotator().Yaw);
        const float AlignDuration=(Band==ELadderBand::TopTransfer) ? .42f : .35f;
        const double Decay=1.-FMath::SmoothStep(0.f,AlignDuration,Clock);
        Rotation=FRotator(0,GetActorRotation().Yaw+SampleMotion(Motion,SourceTime).Facing+Correction*Decay,0).Quaternion();
    }
    else if(!bExiting && Band!=ELadderBand::Rungs)
    {
        const auto Heading=[&](double Time)
        {
            return Track.Source->ExtractRootTrackTransform(FAnimExtractContext(Time),nullptr).Rotator().Yaw;
        };
        const double First=Heading(0), Final=GroundRotation.Rotator().Yaw+Heading(Track.Duration)-First;
        const double Align=FMath::FindDeltaAngleDegrees(Final,GetActorRotation().Yaw);
        const double Alpha=FMath::SmoothStep(0.f,FMath::Max(.12f,Track.WarpEnd),SourceTime);
        Rotation=FRotator(0,GroundRotation.Rotator().Yaw+Heading(SourceTime)-First+Alpha*Align,0).Quaternion();
    }
    // Preserve motion vectors and cloth continuity during continuous climbing.
    Rider->SetActorLocationAndRotation(Position,Rotation,false,nullptr,ETeleportType::None);
}

void ASoulLadder::SetHandAndFootContacts()
{
    if(!Rider)return;
    const int32 RungCount=FMath::Max(4,FMath::RoundToInt((LandingHeight-25.f)/float(LadderRungPitch)));

    Anim->LadderFrame=GetActorTransform();
    Anim->ContactStyle = ContactStyle;
    Anim->GripPose = GripPose;
    Anim->RungPitch=float(LadderRungPitch);
    Anim->RungBaseZ=float(RungBaseZ);
    Anim->LastRung=RungCount-1;
    Anim->CapsuleZ=GetActorTransform().InverseTransformPosition(Position).Z;

    Anim->bSliding=false;
    Anim->bUpCycle=false;
    Anim->bCurveHandIK=false;
    Anim->bTopVaultGrab=false;
    Anim->bCurveSideRailRight=false; Anim->bSideRailRight=false;
    Anim->SideRailWeight=0.f;
    Anim->HintRung[0]=-1; Anim->HintRung[1]=-1;
    Anim->HandIKScale[0]=1.f; Anim->HandIKScale[1]=1.f;
    for(int I=0;I<4;++I) Anim->ContactWeight[I]=0.f;

    const auto& Skel=Body->GetSkeletalMeshAsset()->GetRefSkeleton();
    for(int I=2;I<4;++I)
    {
        const int Ball=Skel.FindBoneIndex(I==3?TEXT("ball_r"):TEXT("ball_l"));
        if(Ball!=INDEX_NONE)Anim->ContactOffset[I]=Skel.GetRefBonePose()[Ball].GetTranslation();
    }

    if(GetRole() == ELadderActionRole::DownLoop)
    {
        // Loop_Down_1: authentic PBZ one-handed right vertical side-rail slide. Left arm stays outstretched in mid-air.
        Anim->bSliding=true;
        Anim->bSideRailRight=true;
        if(bReversingToDown && BlendAge<0.28f)
        {
            // Coordinated smooth handoff from climb-up/hold rung grip to right vertical side-rail slide.
            const float T=FMath::Clamp(BlendAge/0.28f,0.f,1.f);
            Anim->SideRailWeight=FMath::SmoothStep(0.10f,0.90f,T);
            Anim->bCurveHandIK=true;
            Anim->HandIKScale[0]=1.f-FMath::SmoothStep(0.0f,0.50f,T);
            Anim->HandIKScale[1]=1.f-FMath::SmoothStep(0.0f,0.65f,T);
            Anim->HintRung[0]=LatchedLeftRung;
            Anim->HintRung[1]=HandoffRightRung;
        }
        else
        {
            Anim->SideRailWeight=1.f;
        }
        Anim->ContactWeight[2]=1.f;
        Anim->ContactWeight[3]=1.f;
    }
    else if(GetRole() == ELadderActionRole::TopEntry)
    {
        Anim->bCurveSideRailRight = true;
    }
    else if(GetRole() != ELadderActionRole::BottomExit)
    {
        // ALL climb-up phases (Start_Bottom*, Loop_Up_1, End_Up_1) are driven by the authored 0-1
        // AnimSequence curves IK_Hand_L and IK_Hand_R so ONLY the grabbing hand enables IK on every rung hold.
        Anim->bCurveHandIK=true;
        if(GetRole() == ELadderActionRole::UpLoop)
        {
            Anim->bUpCycle=true;
            Anim->ContactWeight[2]=1.f;
            Anim->ContactWeight[3]=1.f;
            if(bBrakingFromDown)
            {
                // Smooth deceleration handoff from right vertical side-rail slide onto the caught wooden rung before resuming climb-up.
                const float T=FMath::Clamp(BrakeAge/FMath::Max(0.05f,BrakeDuration),0.f,1.f);
                Anim->bSideRailRight=(T<0.72f);
                Anim->SideRailWeight=1.f-FMath::SmoothStep(0.12f,0.68f,T);
                Anim->HandIKScale[0]=0.f;
                Anim->HandIKScale[1]=FMath::SmoothStep(0.28f,0.90f,T);
                Anim->HintRung[0]=-1;
                Anim->HintRung[1]=HandoffRightRung;
            }
            else
            {
                for (const auto& Leap : ActiveLeaps)
                    if (Leap.HandSide == 0 && Leap.LatchTime >= 0.f && SourceTime >= Leap.LatchTime)
                        LatchedLeftRung = Leap.Rung;
                Anim->HintRung[0] = LeapHint(0, SourceTime, LatchedLeftRung);
                Anim->HintRung[1] = LeapHint(1, SourceTime, -1);
            }
        }
        else if(GetRole() == ELadderActionRole::BottomEntry)
        {
            Anim->HintRung[0]=LatchedLeftRung;
            // Let Start_BottomFront's right hand latch its true nearest rung.
            Anim->HintRung[1]=-1;
        }
        else if(GetRole() == ELadderActionRole::TopExit)
        {
            // End_Up_1 (StopClimb_2): both hands lock onto the top rung (Z = 1680) while IK_Hand_L / IK_Hand_R == 1.
            Anim->bTopVaultGrab=true;
            Anim->HintRung[0]=Anim->LastRung;
            Anim->HintRung[1]=Anim->LastRung;
        }
    }
}

void ASoulLadder::Emit(FName Name,FName Sound)
{
    ++EventsIssued; LastTraversalEvent=Name; OnLadderEvent.Broadcast(Name);
    if(auto* Wave=Sounds.FindRef(Sound).Get())UGameplayStatics::PlaySoundAtLocation(this,Wave,Rider ? Rider->GetActorLocation() : GetActorLocation());
}
void ASoulLadder::ResolveLanding()
{
    if(!Rider || !bAtBoundary)return;
    Emit(bDescending ? TEXT("ExitBottom") : TEXT("ExitTop"));
    Release();
}
void ASoulLadder::Release()
{
    if(!Rider)return;
    StopSlide();
    if(TransitionArm.IsValid())
    {
        TransitionArm->CameraLagMaxDistance=SavedLagLimit;
        TransitionArm->bEnableCameraLag=bSavedLocationLag;
    }
    if(Controller.IsValid())Controller->SetIgnoreMoveInput(false);
    Rider->StopJumping(); Rider->ResetJumpState();
    Rider->GetCapsuleComponent()->SetCollisionEnabled(SavedCollision);
    Rider->GetCharacterMovement()->bOrientRotationToMovement=bOrient;
    Rider->bUseControllerRotationYaw=bYaw;
    Rider->GetCharacterMovement()->SetMovementMode(MOVE_Walking);
    if(auto* Camera=Rider->FindComponentByClass<USoulZiplineCamera>()) Camera->SetComponentTickEnabled(bCameraWasTicking);
    Body->RemoveTickPrerequisiteActor(this);
    const auto* ExitTrack=FindActiveTimeline();
    Anim->Secondary=nullptr;Anim->SecondaryWeight=0;
    Anim->bSliding=false;Anim->bUpCycle=false;Anim->bCurveHandIK=false;Anim->bTopVaultGrab=false;Anim->bCurveSideRailRight=false; Anim->bSideRailRight=false;Anim->SideRailWeight=0.f;
    Anim->HintRung[0]=-1;Anim->HintRung[1]=-1;
    Anim->HandIKScale[0]=1.f;Anim->HandIKScale[1]=1.f;
    for(float& W:Anim->ContactWeight)W=0;
    if(bExiting && ExitTrack && ExitTrack->BlendOut>0)
    {
        Anim->ReturnAge=0;Anim->ReturnDuration=ExitTrack->BlendOut;Anim->ReturnShape=ExitTrack->OutShape;
        Anim->ReturnRate=ExitTrack->Rate.GetRichCurveConst()->Eval(SourceTime,1.f);
    }
    else {Anim->Primary=nullptr;Anim->PoseWeight=0;Anim->ReturnDuration=0;}
    ActiveAction=nullptr; ActiveClip=nullptr;
    Anim=nullptr; Body=nullptr; Rider=nullptr; PriorClip=nullptr; TimelineName=NAME_None;
    LatchedLeftRung=HandoffRightRung=-1; ActiveLeaps.Reset(); PriorClipRate=1.f; ActiveBlendIn=0.25f; CachedEntryCursor=0.f;
    PrevPosZ=0.0; CurrentVelZ=0.0; InertiaVelZ=0.0; InertiaAge=InertiaDuration=0.f;
    ReverseInputAge=ReverseCooldownLeft=BrakeAge=0.f;
    ResumeRateRampAge=1.f;
    bBrakingFromDown=bPendingUpReverse=bReversingToDown=false;
    bAtBoundary=false; bPromptHiddenForRide=false; Band=ELadderBand::Ground;
}
void ASoulLadder::RefreshInteractionPrompt()
{
    // Avoid per-frame screen projection and input-device queries while actively riding the ladder.
    if(Rider)
    {
        if(Prompt && !bPromptHiddenForRide)
        {
            Prompt->TransitionToState(EPlumPoleInteractUIState::None);
            bPromptHiddenForRide=true;
        }
        return;
    }
    bPromptHiddenForRide=false;
    auto* PC=Controller.Get(); if(!PC || !PC->GetLocalPlayer())return;
    if(!Prompt)
    {
        Prompt=CreateWidget<UPlumPoleInteractPromptWidget>(PC);
        if(!Prompt)return;
        Prompt->AddToPlayerScreen(); Prompt->SetAlignmentInViewport(FVector2D(.5,.5)); Prompt->SetVisibility(ESlateVisibility::HitTestInvisible);
    }
    auto* Pawn=Cast<ACharacter>(PC->GetPawn()); if(!Pawn)return;
    const bool Upper=FVector::DistSquared(Pawn->GetActorLocation(),Deck(true))<FVector::DistSquared(Pawn->GetActorLocation(),Deck(false));
    const FVector Anchor=Deck(Upper)+GetActorForwardVector()*(Upper?-70:75)+FVector::UpVector*95;
    FVector2D Screen; auto State=EPlumPoleInteractUIState::None;
    if(FVector::DistSquared(Anchor,Pawn->GetActorLocation())<800.*800. && PC->ProjectWorldLocationToScreen(Anchor,Screen,true))
    {
        Prompt->SetPositionInViewport(Screen,true);
        State=NearbyEnd(Pawn)>=0 ? EPlumPoleInteractUIState::InputAction : EPlumPoleInteractUIState::Virtual;
    }
    if(auto* Devices=GEngine->GetEngineSubsystem<UInputDeviceSubsystem>())
    {
        const auto Device=Devices->GetMostRecentlyUsedHardwareDevice(PC->GetLocalPlayer()->GetPlatformUserId());
        const FString Id=Device.HardwareDeviceIdentifier.ToString();
        const bool PS=Id.Contains(TEXT("Dual"))||Id.Contains(TEXT("PlayStation"));
        Prompt->SetUsingGamepad(bPad);
        Prompt->SetGamepadIconStyle(PS?EPlumPoleGamepadIconStyle::PlayStation:EPlumPoleGamepadIconStyle::Xbox);
    }
    Prompt->TransitionToState(State); Prompt->AdvanceAnimation(GetWorld()->GetDeltaSeconds());
}
