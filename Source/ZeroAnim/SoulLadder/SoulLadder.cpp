#include "SoulLadder.h"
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
constexpr double Pitch=50.0, RungBaseZ=30.0, CaptureHeight=1704.0, BodyX=-60.0;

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
    static ConstructorHelpers::FObjectFinder<UAnimSequence> M(TEXT("/Game/SoulLadder/Animations/Manny/Manny_Hun_Ladder_Up_L"));
    static ConstructorHelpers::FObjectFinder<UAnimSequence> Y(TEXT("/Game/SoulLadder/Animations/YuYao/YuYao_Hun_Ladder_Up_L"));
    MannyGrip=M.Object; YuYaoGrip=Y.Object;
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
    const int32 RungCount=FMath::Max(4,FMath::RoundToInt((LandingHeight-25.f)/float(Pitch)));
    Sections->AddInstance(FTransform(FRotator(0,90,0),FVector(0,0,-25.0)));
    for(int32 I=0;I<RungCount-1;++I)
        Sections->AddInstance(FTransform(FRotator(0,90,0),FVector(0,0,25.0+I*Pitch)));
    Cap->SetStaticMesh(TopMesh);
    Cap->SetRelativeLocationAndRotation(FVector(0,0,25.0+(RungCount-1)*Pitch),FRotator(0,90,0));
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
        const auto* TP=Timelines.Find(TimelineName);
        if(!TP)
        {
            Arm->TargetArmLength=FMath::Lerp(Arm->TargetArmLength,350.f,1.f-FMath::Exp(-2.f*Dt));
            return;
        }
        const auto& T=*TP;
        const bool TopMount=bDescending && !bExiting && Band==ELadderBand::TopTransfer;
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
    FName Entry=End ? (bNextAlternateTop ? TEXT("Start_Top_02") : TEXT("Start_Top")) : TEXT("Start_BottomFront");
    if(!End && Approach.X>0.)
    {
        const bool Run=Approach.X>80. || Pawn->GetVelocity().SizeSquared2D()>FMath::Square(160.);
        Entry=Approach.Y>=0 ? (Run?TEXT("Start_BottomBack_Left_Run"):TEXT("Start_BottomBack_Left")) :
                             (Run?TEXT("Start_BottomBack_Right_Run"):TEXT("Start_BottomBack_Right"));
    }
    Body=ASoulZipline::PoseMesh(Pawn);
    const auto& Clips=Body==Pawn->GetMesh()?MannyClips:YuYaoClips;
    for(const FName Required:{Entry,End?FName(TEXT("Loop_Down_1")):FName(TEXT("Loop_Up_1")),End?FName(TEXT("End_Down_1")):FName(TEXT("End_Up_1"))})
    {
        const auto* T=Timelines.Find(Required);
        if(!ensure(T && T->Duration>0 && T->Source && Clips.FindRef(T->Clip)))return;
    }
    const auto Graph=Body==Pawn->GetMesh() ? MannyGraph : YuYaoGraph;
    if(!Graph) return;
    FPoseSnapshot Ground; Body->SnapshotPose(Ground);
    // Reuse existing ladder AnimInstance on repeat climbs to avoid synchronous AnimInstance rebuild hitches.
    auto* ExistingAnim=Cast<USoulLadderAnimation>(Body->GetAnimInstance());
    if(!ExistingAnim || ExistingAnim->GetClass()!=Graph)
    {
        Body->SetAnimInstanceClass(Graph);
        ExistingAnim=Cast<USoulLadderAnimation>(Body->GetAnimInstance());
    }
    Anim=ExistingAnim;
    if(!Anim) return;
    Anim->ReturnDuration=0;Anim->Primary=nullptr;Anim->Secondary=nullptr;
    Anim->GroundLocalPose=MoveTemp(Ground.LocalTransforms); ++Anim->GroundPoseRevision;
    if(End)bNextAlternateTop=!bNextAlternateTop;
    Rider=Pawn; bDescending=End==1; bExiting=bAtBoundary=bCanCancel=bPromptHiddenForRide=false;
    bBrakingFromDown=bPendingUpReverse=bReversingToDown=false;
    LatchedLeftRung=LoopUpMidRung=LoopUpEndRung=-1; LoopUpCycle=0; PriorClipRate=1.f; ActiveBlendIn=0.25f; CachedEntryCursor=0.f;
    LoopUpMidDeltaZ=LoopUpEndDeltaZ=0.0; InertiaAge=InertiaDuration=0.f; InertiaVelZ=0.0;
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
    Emit(TEXT("Attach")); BeginTimeline(Entry,End ? ELadderBand::TopTransfer : ELadderBand::BottomTransfer);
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
UAnimSequence* ASoulLadder::Clip(FName Name) const
{
    return (Body==Rider->GetMesh() ? MannyClips : YuYaoClips).FindRef(Name);
}
FVector ASoulLadder::RootTravel(float T) const
{
    const auto& Track=Timelines.FindChecked(TimelineName);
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
    for(const auto& Event:Timelines.FindChecked(TimelineName).Events)
    {
        if(Event.Time<=From || Event.Time>To)continue;
        const FName Name=Event.Name;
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
    }
}

const TArray<FLadderMotionKey>& ASoulLadder::MotionKeys(const FLadderTimeline& Track) const
{
    return bReface && !Track.RefaceMotion.IsEmpty() ? Track.RefaceMotion : Track.Motion;
}

void ASoulLadder::BeginTimeline(FName Name,ELadderBand Next,float OverrideStartCursor,float OverrideBlendIn)
{
    if(SlideAudio && (Next!=ELadderBand::Rungs || !bDescending || Name!=TEXT("Loop_Down_1"))) StopSlide();
    const bool Repeat=Band==ELadderBand::Rungs && Next==Band && TimelineName==Name && OverrideStartCursor<0.f;
    if(!Repeat && !TimelineName.IsNone())
    {
        if(bBrakingFromDown)
            PriorClipRate=0.01f;
        else if(const auto* PrevTrack=Timelines.Find(TimelineName))
            PriorClipRate=FMath::Max(.01f,PrevTrack->Rate.GetRichCurveConst()->Eval(SourceTime,1.f));
        else
            PriorClipRate=1.f;
    }
    PriorClip=Repeat ? nullptr : Anim->Primary.Get(); PriorClipTime=Anim->PrimaryTime;
    PhaseOrigin=Position;
    GroundRotation=Rider->GetActorQuat();
    const auto& Track=Timelines.FindChecked(Name);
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
        if(Name!=TEXT("Loop_Down_1")) bReversingToDown=false;
        bBrakingFromDown=false;
        BrakeXYDelta=FVector::ZeroVector;
        ResumeRateRampAge=1.f;
    }
    LoopUpMidDeltaZ=LoopUpEndDeltaZ=0.0;
    LoopUpMidRung=LoopUpEndRung=-1;
    if(Name==TEXT("Loop_Up_1")) LoopUpCycle=Repeat?(LoopUpCycle+1):0;
    else
    {
        LoopUpCycle=0;
        if(Next!=ELadderBand::BottomTransfer && !bReversingToDown) LatchedLeftRung=-1;
    }
    bReface=!Track.RefaceMotion.IsEmpty() && FMath::Abs(FMath::FindDeltaAngleDegrees(GetActorRotation().Yaw,GroundRotation.Rotator().Yaw))<90.;
    ActiveBlendIn=(OverrideBlendIn>=0.f) ? OverrideBlendIn : Track.BlendIn;
    Band=Next; TimelineName=Name; SourceTime=StartTime; BlendAge=Repeat?ActiveBlendIn:0.f;

    // Rung-aligned leap micro-warp for Loop_Up_1 and deterministic receiving-rung hint for BottomTransfer:
    // Up_Fast_2 jumps +361.6 cm (7.23 rungs) per leap, so raw hands drift +/-25 cm from 50 cm rungs.
    // Gently distributing <= +/-25 cm (< 7% speed variance) across each airborne leap brings each raw
    // catching palm cradle within ~2 cm of its physical wooden rung, completely eliminating any "IK drag" feel.
    if(!bDescending && Rider && Body)
    {
        const bool Yuu=Body!=Rider->GetMesh();
        const int32 RungCount=FMath::Max(4,FMath::RoundToInt((LandingHeight-25.f)/float(Pitch)));
        const int32 MaxRung=RungCount-1;
        const double PalmTargetZOff=Yuu ? 2.0 : 2.3;
        const double MeshRelZ=Rider->GetMesh()->GetRelativeLocation().Z;
        const double MidPalmOff=(Yuu ? 157.5 : 150.5)+MeshRelZ;
        const double EndPalmOff=(Yuu ? 158.5 : 151.0)+MeshRelZ;
        if(Next==ELadderBand::BottomTransfer)
        {
            const auto& EntryKeys=MotionKeys(Track);
            if(EntryKeys.Num()>=2)
            {
                const float Half=Rider->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
                const double StiltLift=FMath::Max(0.0,(double(Half)+MeshRelZ)-1.0);
                const double EntryAlignZ=(FMath::RoundToDouble(StiltLift/Pitch)*Pitch-StiltLift)*FMath::SmoothStep(15.0,80.0,double(EntryKeys.Last().Center.Z));
                const double EndCapZ=EntryKeys.Last().Center.Z+Half+2.0+EntryAlignZ;
                LatchedLeftRung=FMath::Clamp(FMath::RoundToInt((EndCapZ+EndPalmOff-(RungBaseZ+PalmTargetZOff))/Pitch),0,MaxRung);
            }
        }
        else if(Name==TEXT("Loop_Up_1"))
        {
            const double CapStartZ=GetActorTransform().InverseTransformPosition(PhaseOrigin).Z;

            if(StartTime<0.50f)
            {
                const double RawMidZ=CapStartZ+GetActorTransform().InverseTransformVectorNoScale(RootTravel(.60f)).Z;
                LoopUpMidRung=FMath::Clamp(FMath::RoundToInt((RawMidZ+MidPalmOff-(RungBaseZ+PalmTargetZOff))/Pitch),0,MaxRung);
                const double DesiredMidCapZ=RungBaseZ+LoopUpMidRung*Pitch+PalmTargetZOff-MidPalmOff;
                LoopUpMidDeltaZ=FMath::Clamp(DesiredMidCapZ-RawMidZ,-25.0,25.0);
            }
            else
            {
                LoopUpMidRung=FMath::Clamp(FMath::RoundToInt((CapStartZ+MidPalmOff-(RungBaseZ+PalmTargetZOff))/Pitch),0,MaxRung);
                LoopUpMidDeltaZ=0.0;
            }
            if(StartTime<1.15f)
            {
                const double RawEndZ=CapStartZ+GetActorTransform().InverseTransformVectorNoScale(RootTravel(1.25f)).Z;
                LoopUpEndRung=FMath::Clamp(FMath::RoundToInt((RawEndZ+EndPalmOff-(RungBaseZ+PalmTargetZOff))/Pitch),0,MaxRung);
                const double DesiredEndCapZ=RungBaseZ+LoopUpEndRung*Pitch+PalmTargetZOff-EndPalmOff;
                LoopUpEndDeltaZ=FMath::Clamp(DesiredEndCapZ-RawEndZ,-25.0,25.0);
            }
            else
            {
                LoopUpEndRung=FMath::Clamp(FMath::RoundToInt((CapStartZ+EndPalmOff-(RungBaseZ+PalmTargetZOff))/Pitch),0,MaxRung);
                LoopUpEndDeltaZ=0.0;
            }
        }
    }

    const FRotator View=Controller->GetControlRotation();
    CameraBaseYaw=LastCameraYaw=View.Yaw; CameraBasePitch=LastCameraPitch=View.Pitch;
    CameraYawTravel=FMath::FindDeltaAngleDegrees(CameraBaseYaw,GetActorRotation().Yaw+Track.CameraYaw);
    Emit(Name); DispatchEvents(-1,0);
}

void ASoulLadder::StartReverseToDown()
{
    if(!Rider || !Timelines.Contains(TEXT("Loop_Down_1")) || !Timelines.Contains(TEXT("End_Down_1"))) return;
    const double StartVelZ=CurrentVelZ;
    const int32 SavedLeft=LatchedLeftRung, SavedMid=LoopUpMidRung;
    bBrakingFromDown=false; bPendingUpReverse=false;
    ReverseInputAge=0.f;
    ReverseCooldownLeft=ReverseCooldown;

    EvaluateRoutePose();
    bDescending=true;
    if(HeightOnLadder<=DistanceToEnd-45.0)
    {
        bExiting=true;
        bReversingToDown=false;
        BeginTimeline(TEXT("End_Down_1"),ELadderBand::BottomTransfer,-1.f,0.25f);
        return;
    }

    // Compute Down_Fast's initial vertical velocity so our C2 inertia layer starts smoothly at StartVelZ.
    double DownVel0=-700.0;
    const auto& DownTrack=Timelines.FindChecked(TEXT("Loop_Down_1"));
    if(DownTrack.Source)
    {
        const FVector R0=DownTrack.Source->ExtractRootTrackTransform(FAnimExtractContext(0.0),nullptr).GetLocation();
        const FVector R1=DownTrack.Source->ExtractRootTrackTransform(FAnimExtractContext(0.05),nullptr).GetLocation();
        const float Rate0=FMath::Max(.01f,DownTrack.Rate.GetRichCurveConst()->Eval(0.f,1.f));
        DownVel0=(R1.Z-R0.Z)/0.05*double(Rate0);
    }
    bReversingToDown=true;
    BeginTimeline(TEXT("Loop_Down_1"),ELadderBand::Rungs,0.f,0.28f);
    LatchedLeftRung=SavedLeft; LoopUpMidRung=SavedMid;
    InertiaDuration=0.24f; InertiaAge=0.f;
    InertiaVelZ=StartVelZ-DownVel0;
}

void ASoulLadder::StartBrakeFromDown()
{
    if(!Rider || !Timelines.Contains(TEXT("Loop_Up_1")) || !Timelines.Contains(TEXT("End_Up_1"))) return;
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
        BeginTimeline(TEXT("End_Up_1"),ELadderBand::TopTransfer,-1.f,0.24f);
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

    const bool Yuu=Body!=Rider->GetMesh();
    const int32 RungCount=FMath::Max(4,FMath::RoundToInt((LandingHeight-25.f)/float(Pitch)));
    const double PalmTargetZOff=Yuu ? 2.0 : 2.3;
    const double MeshRelZ=Rider->GetMesh()->GetRelativeLocation().Z;
    const double MidPalmOff=(Yuu ? 157.5 : 150.5)+MeshRelZ;
    const int32 BrakeRung=FMath::Clamp(FMath::RoundToInt((EstStopCapZ+MidPalmOff-(RungBaseZ+PalmTargetZOff))/Pitch),2,RungCount-2);
    const double DesiredStopCapZ=FMath::Clamp(RungBaseZ+BrakeRung*Pitch+PalmTargetZOff-MidPalmOff,MinSafeCapZ,MaxSafeCapZ);
    const double DeltaCapZ=DesiredStopCapZ-CapStartZ;
    const FVector LocalStart=GetActorTransform().InverseTransformPosition(Position);
    const FVector LocalXYFix(BodyX-LocalStart.X,-2.0-LocalStart.Y,0.0);
    const FVector WorldXYFix=GetActorTransform().TransformVectorNoScale(LocalXYFix);

    EvaluateRoutePose();
    bDescending=false; bReversingToDown=false;
    BeginTimeline(TEXT("Loop_Up_1"),ELadderBand::Rungs,0.60f,BrakeT);
    bBrakingFromDown=true;
    BrakeAge=0.f; BrakeDuration=BrakeT;
    BrakeXYDelta=WorldXYFix;
    LoopUpMidRung=BrakeRung; LoopUpMidDeltaZ=0.0; LoopUpEndDeltaZ=0.0;
    InertiaDuration=BrakeT; InertiaAge=0.f;
    InertiaVelZ=2.0*DeltaCapZ/double(BrakeT);
}

void ASoulLadder::ResumeUpFromBrake()
{
    if(!Rider || !Timelines.Contains(TEXT("Loop_Up_1")) || !Timelines.Contains(TEXT("End_Up_1"))) return;
    bBrakingFromDown=false; bPendingUpReverse=false;
    InertiaDuration=0.f; InertiaAge=0.f; InertiaVelZ=0.0;

    const float Half=Rider->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
    const double StiltLift=FMath::Max(0.0,(double(Half)+Rider->GetMesh()->GetRelativeLocation().Z)-1.0);
    if(HeightOnLadder>=LandingHeight-DistanceToEnd-StiltLift)
    {
        EvaluateRoutePose();
        bDescending=false; bExiting=true;
        BeginTimeline(TEXT("End_Up_1"),ELadderBand::TopTransfer,-1.f,0.24f);
        return;
    }

    const auto& Track=Timelines.FindChecked(TEXT("Loop_Up_1"));
    // Continue directly from the exact current SourceTime (zero pose jump) with a smooth acceleration ramp.
    const float ResumeTime=FMath::Clamp(SourceTime,0.0f,Track.Duration-0.02f);
    PhaseOrigin=Position;
    SourceTime=ResumeTime; CachedEntryCursor=ResumeTime;
    CachedRootStart=Track.Source ? Track.Source->ExtractRootTrackTransform(FAnimExtractContext(double(ResumeTime)),nullptr).GetLocation() : FVector::ZeroVector;
    PriorClip=nullptr; BlendAge=ActiveBlendIn;
    ResumeRateRampAge=0.f; ResumeRateRampDuration=0.18f;

    if(Body)
    {
        const bool Yuu=Body!=Rider->GetMesh();
        const int32 RungCount=FMath::Max(4,FMath::RoundToInt((LandingHeight-25.f)/float(Pitch)));
        const int32 MaxRung=RungCount-1;
        const double PalmTargetZOff=Yuu ? 2.0 : 2.3;
        const double MeshRelZ=Rider->GetMesh()->GetRelativeLocation().Z;
        const double MidPalmOff=(Yuu ? 157.5 : 150.5)+MeshRelZ;
        const double EndPalmOff=(Yuu ? 158.5 : 151.0)+MeshRelZ;
        const double CapStartZ=GetActorTransform().InverseTransformPosition(PhaseOrigin).Z;

        if(ResumeTime<0.50f)
        {
            const double RawMidZ=CapStartZ+GetActorTransform().InverseTransformVectorNoScale(RootTravel(.60f)).Z;
            LoopUpMidRung=FMath::Clamp(FMath::RoundToInt((RawMidZ+MidPalmOff-(RungBaseZ+PalmTargetZOff))/Pitch),0,MaxRung);
            const double DesiredMidCapZ=RungBaseZ+LoopUpMidRung*Pitch+PalmTargetZOff-MidPalmOff;
            LoopUpMidDeltaZ=FMath::Clamp(DesiredMidCapZ-RawMidZ,-25.0,25.0);
        }
        else
        {
            LoopUpMidDeltaZ=0.0;
        }
        if(ResumeTime<1.15f)
        {
            const double RawEndZ=CapStartZ+GetActorTransform().InverseTransformVectorNoScale(RootTravel(1.25f)).Z;
            LoopUpEndRung=FMath::Clamp(FMath::RoundToInt((RawEndZ+EndPalmOff-(RungBaseZ+PalmTargetZOff))/Pitch),0,MaxRung);
            const double DesiredEndCapZ=RungBaseZ+LoopUpEndRung*Pitch+PalmTargetZOff-EndPalmOff;
            LoopUpEndDeltaZ=FMath::Clamp(DesiredEndCapZ-RawEndZ,-25.0,25.0);
        }
        else
        {
            LoopUpEndDeltaZ=0.0;
        }
    }
    Emit(TEXT("LadderResumeUp"));
}

void ASoulLadder::EvaluatePosition()
{
    const auto& Track=Timelines.FindChecked(TimelineName);
    const auto& Keys=MotionKeys(Track);
    if(Keys.Num()>=2)
    {
        const auto Key=SampleMotion(Keys,SourceTime);
        const float Half=Rider->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
        const double StiltLift=FMath::Max(0.0,(double(Half)+Rider->GetMesh()->GetRelativeLocation().Z)-1.0);
        const bool bTopExit=(bExiting && !bDescending);
        const bool bBottomEntry=(!bExiting && !bDescending && Band==ELadderBand::BottomTransfer);
        const double BottomEntryPhaseZ=bBottomEntry ? (FMath::RoundToDouble(StiltLift/Pitch)*Pitch-StiltLift) : 0.0;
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
            if(!bDescending && Band==ELadderBand::Rungs)
            {
                // Strictly confine rung-alignment micro-warp to free airborne intervals between IK_Hand_L/R contact windows.
                const double Leap1=(CachedEntryCursor<0.50f) ? FMath::SmoothStep(0.13f,0.43f,SourceTime) : 0.0;
                const double Leap2=(CachedEntryCursor<1.15f) ? FMath::SmoothStep(0.79f,1.13f,SourceTime) : 0.0;
                const double MicroZ=LoopUpMidDeltaZ*Leap1+(LoopUpEndDeltaZ-LoopUpMidDeltaZ)*Leap2;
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
            SourceTime=0.60f;
            EvaluatePosition();
            if(HeightOnLadder<=DistanceToEnd-45.0)
            {
                EvaluateRoutePose();
                bDescending=true; bExiting=true; bBrakingFromDown=false;
                BeginTimeline(TEXT("End_Down_1"),ELadderBand::BottomTransfer,-1.f,0.22f);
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

    auto InUpRungGrabWindow=[](float PrevT, float CurT) -> bool
    {
        if(CurT<=0.085f) return true;
        if((PrevT<0.58f && CurT>=0.58f) || (CurT>=0.55f && CurT<=0.72f)) return true;
        if((PrevT<1.24f && CurT>=1.24f) || CurT>=1.21f) return true;
        return false;
    };

    if(bAllowMidClimbReverse && !bExiting && Band==ELadderBand::Rungs && !bDescending && bPendingUpReverse)
    {
        if(InUpRungGrabWindow(SourceTime,SourceTime))
        {
            StartReverseToDown(); UpdateVelocity(); return;
        }
    }

    // Step cleanly using variable rate accuracy without unnecessary 240Hz redundant EvaluatePosition calls.
    while(Dt>UE_SMALL_NUMBER && !bAtBoundary)
    {
        const auto& Track=Timelines.FindChecked(TimelineName);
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
            BeginTimeline(bDescending?TEXT("End_Down_1"):TEXT("End_Up_1"),bDescending?ELadderBand::BottomTransfer:ELadderBand::TopTransfer);
        }
        else
        {
            if(bAllowMidClimbReverse && !bExiting && Band==ELadderBand::Rungs && !bDescending && bPendingUpReverse)
            {
                if(InUpRungGrabWindow(Old,SourceTime))
                {
                    StartReverseToDown();
                    break;
                }
            }
            if(SourceTime>=Track.Duration)
            {
                if(bExiting){bAtBoundary=true;break;}
                EvaluateRoutePose();
                BeginTimeline(bDescending?TEXT("Loop_Down_1"):TEXT("Loop_Up_1"),ELadderBand::Rungs);
                // If reverse input was pre-buffered during BottomTransfer / TopTransfer, evaluate cleanly on Rungs entry.
                if(bAllowMidClimbReverse && ReverseInputAge>=ReverseDebounceTime && ReverseCooldownLeft<=0.f)
                {
                    if(!bDescending && Axis<-ReverseInputThreshold)
                    {
                        StartReverseToDown(); break;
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
    const auto& Track=Timelines.FindChecked(TimelineName);
    Anim->Primary=Clip(Track.Clip); Anim->PrimaryTime=SourceTime;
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
    // Use ETeleportType::None during continuous climbing so TSR/TAA motion vectors, Chaos cloth,
    // and YuYao's 4 Groom hair solvers remain continuous instead of resetting every frame.
    Rider->SetActorLocationAndRotation(Position,Rotation,false,nullptr,ETeleportType::None);
}

void ASoulLadder::SetHandAndFootContacts()
{
    if(!Rider)return;
    const bool Yuu=Body!=Rider->GetMesh();
    const int32 RungCount=FMath::Max(4,FMath::RoundToInt((LandingHeight-25.f)/float(Pitch)));

    Anim->LadderFrame=GetActorTransform();
    Anim->bYuYaoHands=Yuu;
    Anim->GripPose=Yuu?YuYaoGrip:MannyGrip;
    Anim->RungPitch=float(Pitch);
    Anim->RungBaseZ=float(RungBaseZ);
    Anim->LastRung=RungCount-1;
    Anim->CapsuleZ=GetActorTransform().InverseTransformPosition(Position).Z;

    Anim->bSliding=false;
    Anim->bUpCycle=false;
    Anim->bCurveHandIK=false;
    Anim->bTopVaultGrab=false;
    Anim->bSideRailRight=false;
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

    if(bDescending && Band==ELadderBand::Rungs)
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
            Anim->HintRung[1]=LoopUpMidRung;
        }
        else
        {
            Anim->SideRailWeight=1.f;
        }
        Anim->ContactWeight[2]=1.f;
        Anim->ContactWeight[3]=1.f;
    }
    else if(bDescending && !bExiting && Band==ELadderBand::TopTransfer)
    {
        // Start_Top / Start_Top_02: hands free during deck approach & 180° flip; catch right side rail at t >= 1.45.
        if(SourceTime>=1.45f)
        {
            Anim->bSideRailRight=true;
            Anim->SideRailWeight=FMath::SmoothStep(1.45f,1.66f,SourceTime);
        }
    }
    else if(!bDescending)
    {
        // ALL climb-up phases (Start_Bottom*, Loop_Up_1, End_Up_1) are driven by the authored 0-1
        // AnimSequence curves IK_Hand_L and IK_Hand_R so ONLY the grabbing hand enables IK on every rung hold.
        Anim->bCurveHandIK=true;
        if(Band==ELadderBand::Rungs)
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
                Anim->HintRung[1]=LoopUpMidRung;
            }
            else
            {
                if(SourceTime>=.90f && LoopUpEndRung>=0) LatchedLeftRung=LoopUpEndRung;
                Anim->HintRung[0]=(SourceTime<.50f) ? LatchedLeftRung : LoopUpEndRung;
                Anim->HintRung[1]=LoopUpMidRung;
            }
        }
        else if(Band==ELadderBand::BottomTransfer && !bExiting)
        {
            Anim->HintRung[0]=LatchedLeftRung;
            // Let Start_BottomFront's right hand latch its true nearest rung (adapts cleanly for both Manny and YuYao's 135cm blade-stilt capsule).
            Anim->HintRung[1]=-1;
        }
        else if(bExiting)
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
    const auto* ExitTrack=Timelines.Find(TimelineName);
    Anim->Secondary=nullptr;Anim->SecondaryWeight=0;
    Anim->bSliding=false;Anim->bUpCycle=false;Anim->bCurveHandIK=false;Anim->bTopVaultGrab=false;Anim->bSideRailRight=false;Anim->SideRailWeight=0.f;
    Anim->HintRung[0]=-1;Anim->HintRung[1]=-1;
    Anim->HandIKScale[0]=1.f;Anim->HandIKScale[1]=1.f;
    for(float& W:Anim->ContactWeight)W=0;
    if(bExiting && ExitTrack && ExitTrack->BlendOut>0)
    {
        Anim->ReturnAge=0;Anim->ReturnDuration=ExitTrack->BlendOut;Anim->ReturnShape=ExitTrack->OutShape;
        Anim->ReturnRate=ExitTrack->Rate.GetRichCurveConst()->Eval(SourceTime,1.f);
    }
    else {Anim->Primary=nullptr;Anim->PoseWeight=0;Anim->ReturnDuration=0;}
    Anim=nullptr; Body=nullptr; Rider=nullptr; PriorClip=nullptr; TimelineName=NAME_None;
    LatchedLeftRung=LoopUpMidRung=LoopUpEndRung=-1; LoopUpCycle=0; PriorClipRate=1.f; ActiveBlendIn=0.25f; CachedEntryCursor=0.f;
    LoopUpMidDeltaZ=LoopUpEndDeltaZ=0.0; PrevPosZ=0.0; CurrentVelZ=0.0; InertiaVelZ=0.0; InertiaAge=InertiaDuration=0.f;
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
