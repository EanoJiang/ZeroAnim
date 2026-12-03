#if WITH_DEV_AUTOMATION_TESTS
#include "SoulLadder.h"
#include "SoulLadderHandAudit.h"
#include "Animation/AnimSequence.h"
#include "../HoloCharacterStand.h"
#include "../HoloCharacterSwitchManager.h"
#include "Camera/CameraActor.h"
#include "Camera/PlayerCameraManager.h"
#include "Camera/CameraComponent.h"
#include "GameFramework/SpringArmComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/Engine.h"
#include "EngineUtils.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "GroomComponent.h"
#include "GroomBindingAsset.h"
#include "InputKeyEventArgs.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Tests/AutomationCommon.h"
#include "UnrealClient.h"

namespace
{
struct FLadderComparisonStart {int32 Route; double X,Y,Facing,ViewYaw,ViewPitch;};
// Trips 0..9:  Manny across all PBZ front, rear-left/right idle/run, and top angles.
// Trips 10..11: YuYao (with 4 grooms) on PBZ Route 4 (front-side) & Route 5 (Start_Top facing).
// Trips 12..13: YuYao 360-degree stress tests (direct behind-ladder rear + off-center top deck corner).
constexpr FLadderComparisonStart CaptureStarts[]={
        {12,-97.102,-11.516,17.256,12.006,-0.175},     // Trip 0:  Manny Front (R12)
        {13,156.389,-0.001,0.000,12.006,-0.175},       // Trip 1:  Manny Top_02 Reface (R13)
        {16,27.755,120.228,-101.077,-98.102,-15.225},  // Trip 2:  Manny BackLeft Idle (R16)
        {17,140.670,-11.293,-151.720,-158.545,-52.169},// Trip 3:  Manny Top Facing (R17)
        {8,18.456,-162.567,97.324,97.324,-7.350},      // Trip 4:  Manny BackRight Idle (R8)
        {11,153.870,-0.059,0.000,148.053,-22.540},     // Trip 5:  Manny Top_02 Reface BackCam (R11)
        {0,185.0,75.0,-150.0,-150.0,-8.0},             // Trip 6:  Manny BackLeft Run (PBZ mirror)
        {9,152.483,-0.088,0.000,127.120,-24.706},      // Trip 7:  Manny Top Reface (R9)
        {10,229.583,-70.410,165.260,164.560,-10.675},  // Trip 8:  Manny BackRight Run (R10)
        {15,153.123,-0.075,0.000,154.422,-24.150},     // Trip 9:  Manny Top_02 Cancel-by-Move (R15)
        {4,-19.739,-96.200,93.389,91.814,-5.950},      // Trip 10: YuYao Front-Side (R4)
        {5,132.586,1.429,175.452,175.277,-53.375},     // Trip 11: YuYao Top Facing (R5)
        {0,72.0,-12.0,175.0,175.0,-10.0},              // Trip 12: YuYao Direct-Rear Behind Ladder (360° stress)
        {0,220.0,85.0,-135.0,-145.0,-30.0},            // Trip 13: YuYao Off-Center Top Deck Corner (360° stress)
};
constexpr int32 TotalTrips = UE_ARRAY_COUNT(CaptureStarts);
constexpr int32 YuYaoSwitchTrip = 10;

class FCheckOriginalLadder final : public IAutomationLatentCommand
{
    FAutomationTestBase& Test;
    int32 Trip=0, Stage=0, Frames=0, Hz=60, VideoFrame=0, VideoTick=0;
    double Start=FPlatformTime::Seconds(), Elapsed=0, OldDt=FApp::GetFixedDeltaTime(), WorstLink=0;
    float PreviousTime=0;
    bool OldFixed=FApp::UseFixedTimeStep(), Capture=false, Record=false, SawLoop=false, SawExit=false, SawCancel=false;
    FName Last;
    FLadderGripAudit GripAudit;
    TWeakObjectPtr<ACameraActor> InspectCamera;
    bool bGripAudit=false, bFullBody=false;

    void Shot(const TCHAR* Label)
    {
        if(Capture && !bFullBody && ((!Record && Trip<4) || Trip>=YuYaoSwitchTrip || Trip==6))
            FScreenshotRequest::RequestScreenshot(FPaths::Combine(FPaths::ProjectSavedDir(),TEXT("SoulLadder/RuntimeFit"),FString::Printf(TEXT("Play_%02d_%s.png"),Trip,Label)),true,false);
    }
public:
    explicit FCheckOriginalLadder(FAutomationTestBase& T):Test(T)
    {
        FParse::Value(FCommandLine::Get(),TEXT("LadderHz="),Hz);
        Capture=FParse::Param(FCommandLine::Get(),TEXT("LadderCapture"));
        Record=FParse::Param(FCommandLine::Get(),TEXT("LadderRecord"));
        bGripAudit=FParse::Param(FCommandLine::Get(),TEXT("LadderHandAudit"));
        bFullBody=FParse::Param(FCommandLine::Get(),TEXT("LadderFullBody"));
        FApp::SetFixedDeltaTime(1./Hz); FApp::SetUseFixedTimeStep(true);
    }
    ~FCheckOriginalLadder(){FApp::SetFixedDeltaTime(OldDt);FApp::SetUseFixedTimeStep(OldFixed);}

    bool Update() override
    {
        if(FPlatformTime::Seconds()-Start>240){Test.AddError(FString::Printf(TEXT("Timeout trip=%d stage=%d"),Trip,Stage));return true;}
        UWorld* W=nullptr;
        for(const auto& C:GEngine->GetWorldContexts())if(C.World() && C.World()->IsGameWorld() && C.World()->GetName().EndsWith(TEXT("Lvl_SoulLadder")))W=C.World();
        auto* PC=W?W->GetFirstPlayerController():nullptr; auto* Pawn=PC?Cast<ACharacter>(PC->GetPawn()):nullptr;
        if(!Pawn)return false;
        TActorIterator<ASoulLadder> Lines(W); if(!Lines)return false;
        auto* L=*Lines; const bool Down=Trip%2!=0;
        auto Key=[&](FKey K,bool On){PC->InputKey(FInputKeyEventArgs(nullptr,INPUTDEVICEID_NONE,K,On?IE_Pressed:IE_Released,On?1.f:0.f,false,FPlatformTime::Cycles64()));};
        ++Frames;
        if(Record && (Trip<2 || (Trip>=10 && Trip<12)) && ++VideoTick%2==0)
        {
            const FString File=FString::Printf(TEXT("SoulLadder/RuntimeFit/film/frame_%04d.png"),VideoFrame++);
            FScreenshotRequest::RequestScreenshot(FPaths::Combine(FPaths::ProjectSavedDir(),File),true,false);
        }
        if(Stage==0)
        {
            const auto& Setup=CaptureStarts[Trip];
            if(Frames==1)
            {
                const FVector Local(Setup.X,Setup.Y,(Down?L->LandingHeight:0)+Pawn->GetCapsuleComponent()->GetScaledCapsuleHalfHeight()+2);
                Pawn->SetActorLocationAndRotation(L->GetActorTransform().TransformPosition(Local),FRotator(0,L->GetActorRotation().Yaw+Setup.Facing,0),false,nullptr,ETeleportType::TeleportPhysics);
                PC->SetControlRotation(FRotator(Setup.ViewPitch,L->GetActorRotation().Yaw+Setup.ViewYaw,0));
            }
            if(Trip==6 && Frames==48-FMath::RoundToInt(.14f*Hz))Key(EKeys::W,true);
            if(Frames<48 || !Pawn->GetCharacterMovement()->IsMovingOnGround() || PC->IsMoveInputIgnored())return false;
            if(Trip==0)
            {
                auto* Sections=L->FindComponentByClass<UInstancedStaticMeshComponent>();
                UStaticMeshComponent* CapComp=nullptr;
                TInlineComponentArray<UStaticMeshComponent*> Meshes(L);
                for(auto* M : Meshes) if(M && !M->IsA<UInstancedStaticMeshComponent>()){CapComp=M; break;}
                const int32 TotalSections=(Sections?Sections->GetInstanceCount():0)+(CapComp && CapComp->GetStaticMesh()?1:0);
                Test.TestEqual(TEXT("Saved ladder has all 35 sections of the captured PBZ actor"),TotalSections,35);
                Test.TestTrue(TEXT("Top cap sits at exact PBZ FoldInTopLadder height (1675 cm)"),CapComp && FMath::IsNearlyEqual(CapComp->GetRelativeLocation().Z,1675.0,1.0));
                Test.TestTrue(TEXT("Original ladder asset threshold"),FMath::IsNearlyEqual(L->DistanceToEnd,230.f));
                Test.TestTrue(TEXT("Placed ladder Blueprint executes the phase nodes"),L->GetClass()->IsFunctionImplementedInScript(TEXT("LadderTick")));
                bool bHasFakeWall=false;
                for(TActorIterator<AActor> It(W);It;++It)
                    if(It->GetName().Contains(TEXT("LowerCameraObstruction")) || It->GetActorLabel().Contains(TEXT("Lower camera obstruction")))
                        bHasFakeWall=true;
                Test.TestFalse(TEXT("No invisible fake camera blocker cube in open level"),bHasFakeWall);
            }
            if(Trip==YuYaoSwitchTrip)
            {
                TInlineComponentArray<UGroomComponent*> Grooms(Pawn);
                Test.TestEqual(TEXT("YuYao has all four groom bindings"),Grooms.Num(),4);
                for(const auto* G:Grooms)Test.TestTrue(TEXT("Groom visible and bound"),G->IsVisible() && G->BindingAsset && G->GroomAsset);
            }
            Key(Down?EKeys::Gamepad_FaceButton_Bottom:EKeys::SpaceBar,true);
            UE_LOG(LogTemp,Display,TEXT("Original ladder input trip=%d speed=%.1f yaw=%.1f pos=%s"),Trip,Pawn->GetVelocity().Size2D(),Pawn->GetActorRotation().Yaw,*Pawn->GetActorLocation().ToString());
            Stage=1; Frames=0; Elapsed=0; SawLoop=SawExit=SawCancel=false; Last=NAME_None; WorstLink=0;
            return false;
        }
        if(Stage==1)
        {
            if(Frames==1){Key(Down?EKeys::Gamepad_FaceButton_Bottom:EKeys::SpaceBar,false); if(Trip==6)Key(EKeys::W,false);}
            if(!L->Rider && Last.IsNone())
            {
                if(Frames<8)return false;
                Test.AddError(FString::Printf(TEXT("No interaction, trip=%d feet=%s velocity=%s"),Trip,*Pawn->GetActorLocation().ToString(),*Pawn->GetVelocity().ToString()));
                return true;
            }
            if(L->Rider)
            {
                Elapsed+=W->GetDeltaSeconds();
                const FName Phase=L->TimelineName;
                if(Phase!=Last)
                {
                    Test.AddInfo(FString::Printf(TEXT("PBZ_PHASE trip=%d t=%.4f source=%.4f h=%.2f %s"),Trip,Elapsed,L->SourceTime,L->HeightOnLadder,*Phase.ToString()));
                    if(Last.IsNone())
                    {
                        const TCHAR* Expected=Down
                            ? ((Trip%4==1)?TEXT("Start_Top_02"):TEXT("Start_Top"))
                            : (Trip==2 ? TEXT("Start_BottomBack_Left")
                            : (Trip==4 || Trip==12 ? TEXT("Start_BottomBack_Right")
                            : (Trip==6 ? TEXT("Start_BottomBack_Left_Run")
                            : (Trip==8 ? TEXT("Start_BottomBack_Right_Run") : TEXT("Start_BottomFront")))));
                        Test.TestEqual(TEXT("Entry selected by end and approach"),Phase,FName(Expected));
                    }
                    if(Phase==(Down?TEXT("Loop_Down_1"):TEXT("Loop_Up_1")))SawLoop=true;
                    if(Phase==(Down?TEXT("End_Down_1"):TEXT("End_Up_1")))SawExit=true;
                }
                else if(L->SourceTime+0.001f<PreviousTime && L->Band!=ELadderBand::Rungs)Test.AddError(TEXT("Transfer phase ran backwards"));
                auto* Body=ASoulZipline::PoseMesh(Pawn);
                auto* A=Cast<USoulLadderAnimation>(Body->GetAnimInstance());
                if(bGripAudit && A)
                {
                    if(Last.IsNone())GripAudit.Bind(L,Body);
                    GripAudit.Measure(L,Body,Trip);
                    if(bFullBody && Capture && (Trip==0 || Trip==1 || Trip==10 || Trip==11))
                    {
                        if(!InspectCamera.IsValid())
                        {
                            InspectCamera=W->SpawnActor<ACameraActor>();
                            PC->SetViewTarget(InspectCamera.Get());
                            auto* Lens=InspectCamera->GetCameraComponent();
                            Lens->SetFieldOfView(45.f);
                            Lens->PostProcessSettings.bOverride_MotionBlurAmount=true;
                            Lens->PostProcessSettings.MotionBlurAmount=0.f;
                        }
                        const FVector Center=Pawn->GetActorLocation()+FVector(0,0,10);
                        const FVector Offset=Down ? FVector(-175.0,190.0,35.0) : FVector(-180.0,-185.0,25.0);
                        const FVector Eye=Center+L->GetActorRotation().RotateVector(Offset);
                        InspectCamera->SetActorLocationAndRotation(Eye,(Center-Eye).Rotation());
                        if(Frames%15==0)
                        {
                            const FString File=FString::Printf(TEXT("SoulLadder/FullBody/trip%02d_%s_%04d.png"),Trip,*Phase.ToString(),Frames);
                            FScreenshotRequest::RequestScreenshot(FPaths::ProjectSavedDir()/File,true,false);
                        }
                    }
                }
                const auto& Track=L->Timelines.FindChecked(Phase);
                if(!A || !A->Primary || !A->Primary->GetName().EndsWith(TEXT("Hun_Ladder_")+Track.Clip.ToString())){Test.AddError(TEXT("Wrong sequence on visible body"));return true;}
                const auto Local=[&](FVector V){return L->GetActorTransform().InverseTransformPosition(V);};
                const FVector Feet=Local(Pawn->GetActorLocation())-FVector::UpVector*(Pawn->GetCapsuleComponent()->GetScaledCapsuleHalfHeight()+2);
                const auto* Cam=PC->PlayerCameraManager.Get();
                if(Cam)
                {
                    const FVector Eye=Local(Cam->GetCameraLocation());
                    const FRotator View=Cam->GetCameraRotation();
                    const FVector WristR=Local(Body->GetSocketLocation(TEXT("hand_r")));
                    const FVector FootL=Local(Body->GetSocketLocation(TEXT("foot_l")));
                    UE_LOG(LogTemp,Display,TEXT("LADDER_COMPARE %d %d %.6f %s %.6f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f"),
                        Trip,CaptureStarts[Trip].Route,Elapsed,*Phase.ToString(),L->SourceTime,Feet.X,Feet.Y,Feet.Z,Pawn->GetActorRotation().Yaw,
                        View.Yaw,View.Pitch,Eye.X,Eye.Y,Eye.Z,WristR.X,WristR.Y,WristR.Z,FootL.X,FootL.Y,FootL.Z);
                }
                WorstLink=FMath::Max(WorstLink,FMath::Abs(double(A->PrimaryTime)-L->SourceTime));
                if(Phase!=Last || PreviousTime<.24f)
                    if(L->SourceTime>=.24f)Shot(L->Band==ELadderBand::Rungs?TEXT("Loop"):(SawExit?TEXT("Exit"):TEXT("Entry")));
                if(SawExit && L->LastTraversalEvent==TEXT("CharacterState.SpecialMove.Interrupt.Cancel"))SawCancel=true;
                if(Trip==2 && !L->bAllowMidClimbReverse && SawLoop && !SawExit && L->SourceTime<.1f)Key(EKeys::S,true);
                if(Trip==2 && !L->bAllowMidClimbReverse && SawExit)Key(EKeys::S,false);
                if(Trip==9 && SawExit && L->SourceTime>1.15f)Key(EKeys::S,true);
                Last=Phase; PreviousTime=L->SourceTime; return false;
            }
            if(bGripAudit)
            {
                Test.AddInfo(FString::Printf(TEXT("GRIP_AUDIT hz=%d trip=%d frames=%d startHolds=%d upHolds=%d endHolds=%d slideFrames=%d freeIK=%.3f maxIKStep=%.2f[%s] backIKX=%.2f upZPull=%.2f slideLeftMaxX=%.1f slideRightErr=(%.2f,%.2f) upGap=%.2f upDepth=%.2f upWrist=%.2f palm=%.1f twist=%.1f"),
                    Hz,Trip,GripAudit.Frames,GripAudit.StartHolds,GripAudit.Holds,GripAudit.EndHolds,GripAudit.SlideFrames,
                    GripAudit.MaxFreeIKOffsetCm,GripAudit.MaxIKStepCm,*GripAudit.WorstIKStepInfo,GripAudit.WorstBackwardIKX,GripAudit.MaxUpHoldZPullCm,
                    GripAudit.MaxSlideLeftX,GripAudit.WorstSlideRightXErr,GripAudit.WorstSlideRightYErr,
                    GripAudit.WorstUpHoldGap,GripAudit.WorstUpDepth,GripAudit.WorstUpWristDist,
                    GripAudit.WorstPalmBend,GripAudit.WorstAxialTwist));
                const float StepLimit = (Hz <= 30) ? 16.f : 10.f;
                Test.TestTrue(TEXT("Free/airborne arms have zero IK override"),GripAudit.MaxFreeIKOffsetCm<0.01f);
                Test.TestTrue(TEXT("No sudden IK arm snap or discontinuity"),GripAudit.MaxIKStepCm<StepLimit);
                Test.TestTrue(TEXT("IK never yanks arms backward"),GripAudit.WorstBackwardIKX>-13.5f);
                if(Down)
                {
                    Test.TestTrue(TEXT("Slide down leaves left arm authentically outstretched in mid-air"),GripAudit.SlideFrames>15 && GripAudit.MaxSlideLeftX<-85.f);
                    Test.TestTrue(TEXT("Slide down keeps right hand smoothly on right vertical side rail"),GripAudit.WorstSlideRightXErr<2.0f && GripAudit.WorstSlideRightYErr<2.0f);
                }
                else
                {
                    Test.TestTrue(TEXT("Climb up curves activate IK on every rung hold (loop + top vault)"),GripAudit.Holds>10 && GripAudit.EndHolds>4);
                    Test.TestTrue(TEXT("Climb up support hand contacts physical rung cleanly without drag"),GripAudit.WorstUpWristDist<3.5f && GripAudit.WorstUpHoldGap<3.0f && GripAudit.WorstUpDepth<2.5f);
                    Test.TestTrue(TEXT("Climb up wrists avoid extreme anatomical kinks"),GripAudit.WorstPalmBend<85.f && GripAudit.WorstAxialTwist<55.f);
                }
                if(InspectCamera.IsValid()){PC->SetViewTarget(Pawn);InspectCamera->Destroy();InspectCamera.Reset();}
            }
            const double Feet=Pawn->GetActorLocation().Z-Pawn->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
            Test.TestTrue(TEXT("Both original loop and dismount were executed"),SawLoop && SawExit);
            Test.TestTrue(TEXT("Reached opposite walking deck"),FMath::Abs(Feet-L->Deck(!Down).Z)<5 && !PC->IsMoveInputIgnored() && Pawn->GetCharacterMovement()->IsMovingOnGround());
            Test.TestTrue(TEXT("Sequence and source clock agree"),WorstLink<.0001);
            Test.TestEqual(TEXT("Correct endpoint"),L->LastTraversalEvent,FName(Down?TEXT("ExitBottom"):TEXT("ExitTop")));
            Test.AddInfo(FString::Printf(TEXT("PBZ_END hz=%d trip=%d pawn=%s t=%.4f feet=%.3f clockError=%.6f"),Hz,Trip,*Pawn->GetClass()->GetName(),Elapsed,Feet,WorstLink));
            Shot(TEXT("Landing"));
            if(Trip==9)
            {
                Test.TestTrue(TEXT("Movement can take over after the landing cancel window"),SawCancel && Elapsed<3.55);
                Key(EKeys::S,false);
            }
            ++Trip;
            if(Trip==TotalTrips)return true;
            if(Trip==YuYaoSwitchTrip)
            {
                for(TActorIterator<AHoloCharacterStand> S(W);S;++S)if(S->CharacterId==TEXT("YuYao"))
                {Pawn->SetActorLocation(S->GetActorLocation()+FVector(60,0,98));Key(EKeys::F,true);break;}
                Stage=2; Frames=0; return false;
            }
            Stage=0; Frames=0; return false;
        }
        Key(EKeys::F,false);
        if(Pawn->GetClass()->GetName()!=TEXT("BP_ZiplineYuYao_C") || PC->IsMoveInputIgnored())return false;
        for(TActorIterator<AHoloCharacterSwitchManager> S(W);S;++S)if(S->IsSwitching())return false;
        Pawn->SetActorLocation(L->Deck(false)+FVector(0,0,Pawn->GetCapsuleComponent()->GetScaledCapsuleHalfHeight()+4.f)); Stage=0; Frames=0; return false;
    }
};
class FCheckBidirectionalReverse final : public IAutomationLatentCommand
{
    FAutomationTestBase& Test;
    // Flows 0..3: Manny (0: Up + brief S tap (<0.08s) + SpaceBar -> ignored (no hover/no jump-off) -> Top,
    //                    1: Up -> Hold S (>=0.08s) -> smooth reverse Down -> Bottom,
    //                    2: Down + brief W tap (<0.08s) + SpaceBar -> ignored (no hover/no jump-off) -> Bottom,
    //                    3: Down -> Hold W (>=0.08s) -> smooth brake & reverse Up -> Top)
    // Flow 4: YuYao (Up -> Hold S -> Down -> Hold W -> Back Up -> Top)
    static constexpr int32 TotalFlows = 5;
    int32 Flow=0, Stage=0, Frames=0, Hz=60, SubStep=0;
    double Start=FPlatformTime::Seconds(), Elapsed=0, OldDt=FApp::GetFixedDeltaTime(), StepTimer=0;
    bool OldFixed=FApp::UseFixedTimeStep(), Capture=false, bGripAudit=false, bFullBody=false;
    bool SawReverseDown=false, SawReverseUp=false, SawBrake=false;
    FName Last;
    FLadderGripAudit GripAudit;
    TWeakObjectPtr<ACameraActor> InspectCamera;

    bool StartsDown(int32 F) const { return F==2 || F==3; }
    bool ExpectsTopExit(int32 F) const { return F==0 || F==3 || F==4; }
public:
    explicit FCheckBidirectionalReverse(FAutomationTestBase& T):Test(T)
    {
        FParse::Value(FCommandLine::Get(),TEXT("LadderHz="),Hz);
        Capture=FParse::Param(FCommandLine::Get(),TEXT("LadderCapture"));
        bGripAudit=FParse::Param(FCommandLine::Get(),TEXT("LadderHandAudit"));
        bFullBody=FParse::Param(FCommandLine::Get(),TEXT("LadderFullBody"));
        FApp::SetFixedDeltaTime(1./Hz); FApp::SetUseFixedTimeStep(true);
    }
    ~FCheckBidirectionalReverse(){FApp::SetFixedDeltaTime(OldDt);FApp::SetUseFixedTimeStep(OldFixed);}

    bool Update() override
    {
        if(FPlatformTime::Seconds()-Start>240){Test.AddError(FString::Printf(TEXT("Reverse test timeout flow=%d stage=%d sub=%d"),Flow,Stage,SubStep));return true;}
        UWorld* W=nullptr;
        for(const auto& C:GEngine->GetWorldContexts())if(C.World() && C.World()->IsGameWorld() && C.World()->GetName().EndsWith(TEXT("Lvl_SoulLadder")))W=C.World();
        auto* PC=W?W->GetFirstPlayerController():nullptr; auto* Pawn=PC?Cast<ACharacter>(PC->GetPawn()):nullptr;
        if(!Pawn)return false;
        TActorIterator<ASoulLadder> Lines(W); if(!Lines)return false;
        auto* L=*Lines;
        auto Key=[&](FKey K,bool On){PC->InputKey(FInputKeyEventArgs(nullptr,INPUTDEVICEID_NONE,K,On?IE_Pressed:IE_Released,On?1.f:0.f,false,FPlatformTime::Cycles64()));};
        const bool Down=StartsDown(Flow);
        ++Frames;

        if(Stage==0)
        {
            if(Frames==1)
            {
                Key(EKeys::W,false); Key(EKeys::S,false); Key(EKeys::SpaceBar,false);
                const FVector Local=Down ? FVector(156.0,0.0,L->LandingHeight+Pawn->GetCapsuleComponent()->GetScaledCapsuleHalfHeight()+2)
                                         : FVector(-97.0,-11.5,Pawn->GetCapsuleComponent()->GetScaledCapsuleHalfHeight()+2);
                Pawn->SetActorLocationAndRotation(L->GetActorTransform().TransformPosition(Local),FRotator(0,L->GetActorRotation().Yaw+(Down?0.0:15.0),0),false,nullptr,ETeleportType::TeleportPhysics);
                PC->SetControlRotation(FRotator(-8.f,L->GetActorRotation().Yaw+12.f,0.f));
            }
            if(Frames<40 || !Pawn->GetCharacterMovement()->IsMovingOnGround() || PC->IsMoveInputIgnored())return false;
            Key(EKeys::SpaceBar,true);
            Stage=1; Frames=0; Elapsed=0; SubStep=0; StepTimer=0;
            SawReverseDown=SawReverseUp=SawBrake=false;
            Last=NAME_None;
            return false;
        }
        if(Stage==1)
        {
            if(Frames==1) Key(EKeys::SpaceBar,false);
            if(!L->Rider && Last.IsNone())
            {
                if(Frames<8)return false;
                Test.AddError(FString::Printf(TEXT("Reverse flow=%d failed to attach"),Flow));
                return true;
            }
            if(L->Rider)
            {
                const double Dt=W->GetDeltaSeconds();
                Elapsed+=Dt;
                const FName Phase=L->TimelineName;
                if(Phase!=Last)
                {
                    Test.AddInfo(FString::Printf(TEXT("REV_PHASE flow=%d t=%.3f src=%.3f h=%.1f brake=%d %s"),
                        Flow,Elapsed,L->SourceTime,L->HeightOnLadder,L->bBrakingFromDown?1:0,*Phase.ToString()));
                }

                if(Flow==0) // Up -> brief S tap (0.04s < 0.08s debounce) + mid-climb SpaceBar -> neither hovers nor jumps off -> reaches Top
                {
                    if(SubStep==0 && L->Band==ELadderBand::Rungs && Phase==TEXT("Loop_Up_1") && L->HeightOnLadder>=500.0)
                    {
                        Key(EKeys::S,true); SubStep=1; StepTimer=0;
                    }
                    else if(SubStep==1)
                    {
                        StepTimer+=Dt;
                        if(StepTimer>=0.04){ Key(EKeys::S,false); SubStep=2; StepTimer=0; }
                    }
                    else if(SubStep==2 && L->HeightOnLadder>=850.0)
                    {
                        Key(EKeys::SpaceBar,true); SubStep=3; StepTimer=0;
                    }
                    else if(SubStep==3)
                    {
                        StepTimer+=Dt;
                        if(StepTimer>=0.05){ Key(EKeys::SpaceBar,false); SubStep=4; }
                    }
                    if(Phase==TEXT("Loop_Down_1")) SawReverseDown=true;
                }
                else if(Flow==1) // Up -> Hold S (0.16s >= 0.08s) mid-leap -> finish leap & reverse Down -> Bottom
                {
                    if(SubStep==0 && L->Band==ELadderBand::Rungs && Phase==TEXT("Loop_Up_1") && L->HeightOnLadder>=650.0 && L->SourceTime>=0.25f)
                    {
                        Key(EKeys::S,true); SubStep=1; StepTimer=0;
                    }
                    else if(SubStep==1)
                    {
                        StepTimer+=Dt;
                        if(StepTimer>=0.16){ Key(EKeys::S,false); SubStep=2; }
                    }
                    if(SubStep>=1 && Phase==TEXT("Loop_Down_1"))
                    {
                        if(!SawReverseDown && bFullBody && Capture)
                            FScreenshotRequest::RequestScreenshot(FPaths::ProjectSavedDir()/TEXT("SoulLadder/FullBodyReverse/rev1_to_down.png"),true,false);
                        SawReverseDown=true;
                    }
                }
                else if(Flow==2) // Down -> brief W tap (0.04s < 0.08s debounce) + mid-climb SpaceBar -> neither brakes/hovers nor jumps off -> reaches Bottom
                {
                    if(SubStep==0 && L->Band==ELadderBand::Rungs && Phase==TEXT("Loop_Down_1") && L->HeightOnLadder<=1150.0)
                    {
                        Key(EKeys::W,true); SubStep=1; StepTimer=0;
                    }
                    else if(SubStep==1)
                    {
                        StepTimer+=Dt;
                        if(StepTimer>=0.04){ Key(EKeys::W,false); SubStep=2; StepTimer=0; }
                    }
                    else if(SubStep==2 && L->HeightOnLadder<=850.0)
                    {
                        Key(EKeys::SpaceBar,true); SubStep=3; StepTimer=0;
                    }
                    else if(SubStep==3)
                    {
                        StepTimer+=Dt;
                        if(StepTimer>=0.05){ Key(EKeys::SpaceBar,false); SubStep=4; }
                    }
                    if(L->bBrakingFromDown) SawBrake=true;
                    if(Phase==TEXT("Loop_Up_1")) SawReverseUp=true;
                }
                else if(Flow==3) // Down -> Hold W (0.16s >= 0.08s) -> smooth brake-catch & reverse UP -> Top
                {
                    if(SubStep==0 && L->Band==ELadderBand::Rungs && Phase==TEXT("Loop_Down_1") && L->HeightOnLadder<=1000.0)
                    {
                        Key(EKeys::W,true); SubStep=1; StepTimer=0;
                    }
                    else if(SubStep==1)
                    {
                        StepTimer+=Dt;
                        if(L->bBrakingFromDown) SawBrake=true;
                        if(StepTimer>=0.16){ Key(EKeys::W,false); SubStep=2; }
                    }
                    else if(SubStep==2)
                    {
                        if(L->bBrakingFromDown) SawBrake=true;
                        if(Phase==TEXT("Loop_Up_1") && !L->bBrakingFromDown)
                        {
                            if(!SawReverseUp && bFullBody && Capture)
                                FScreenshotRequest::RequestScreenshot(FPaths::ProjectSavedDir()/TEXT("SoulLadder/FullBodyReverse/rev3_to_up.png"),true,false);
                            SawReverseUp=true;
                        }
                    }
                }
                else if(Flow==4) // YuYao double reversal: Up -> Hold S -> Down -> Hold W -> Back UP -> Top
                {
                    if(SubStep==0 && L->Band==ELadderBand::Rungs && Phase==TEXT("Loop_Up_1") && L->HeightOnLadder>=850.0)
                    {
                        Key(EKeys::S,true); SubStep=1; StepTimer=0;
                    }
                    else if(SubStep==1)
                    {
                        StepTimer+=Dt;
                        if(StepTimer>=0.16){ Key(EKeys::S,false); SubStep=2; }
                    }
                    else if(SubStep==2 && Phase==TEXT("Loop_Down_1") && L->HeightOnLadder<=700.0)
                    {
                        SawReverseDown=true;
                        Key(EKeys::W,true); SubStep=3; StepTimer=0;
                    }
                    else if(SubStep==3)
                    {
                        StepTimer+=Dt;
                        if(L->bBrakingFromDown) SawBrake=true;
                        if(StepTimer>=0.16){ Key(EKeys::W,false); SubStep=4; }
                    }
                    else if(SubStep==4)
                    {
                        if(L->bBrakingFromDown) SawBrake=true;
                        if(Phase==TEXT("Loop_Up_1") && !L->bBrakingFromDown)
                        {
                            if(!SawReverseUp && bFullBody && Capture)
                                FScreenshotRequest::RequestScreenshot(FPaths::ProjectSavedDir()/TEXT("SoulLadder/FullBodyReverse/rev4_yuyao_back_up.png"),true,false);
                            SawReverseUp=true;
                        }
                    }
                }

                auto* Body=ASoulZipline::PoseMesh(Pawn);
                auto* A=Cast<USoulLadderAnimation>(Body->GetAnimInstance());
                if(bGripAudit && A)
                {
                    if(Last.IsNone()) GripAudit.Bind(L,Body);
                    GripAudit.Measure(L,Body,Flow);
                }
                if(bFullBody && Capture)
                {
                    if(!InspectCamera.IsValid())
                    {
                        InspectCamera=W->SpawnActor<ACameraActor>();
                        PC->SetViewTarget(InspectCamera.Get());
                        auto* Lens=InspectCamera->GetCameraComponent();
                        Lens->SetFieldOfView(45.f);
                        Lens->PostProcessSettings.bOverride_MotionBlurAmount=true;
                        Lens->PostProcessSettings.MotionBlurAmount=0.f;
                    }
                    const FVector Center=Pawn->GetActorLocation()+FVector(0,0,10.0);
                    const FVector Offset=(L->bBrakingFromDown)
                        ? FVector(-220.0,225.0,-5.0)
                        : (L->TimelineName==TEXT("Loop_Down_1") ? FVector(-175.0,190.0,35.0) : FVector(-180.0,-185.0,25.0));
                    const FVector Eye=Center+L->GetActorRotation().RotateVector(Offset);
                    InspectCamera->SetActorLocationAndRotation(Eye,(Center-Eye).Rotation());
                }
                Last=Phase; return false;
            }

            Key(EKeys::W,false); Key(EKeys::S,false); Key(EKeys::SpaceBar,false);
            const bool ExpectTop=ExpectsTopExit(Flow);
            const double Feet=Pawn->GetActorLocation().Z-Pawn->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
            Test.TestEqual(FString::Printf(TEXT("Flow %d reached expected endpoint"),Flow),L->LastTraversalEvent,FName(ExpectTop?TEXT("ExitTop"):TEXT("ExitBottom")));
            Test.TestTrue(FString::Printf(TEXT("Flow %d landed cleanly on deck"),Flow),FMath::Abs(Feet-L->Deck(ExpectTop).Z)<5 && !PC->IsMoveInputIgnored() && Pawn->GetCharacterMovement()->IsMovingOnGround());
            if(Flow==0) Test.TestTrue(TEXT("Flow 0 brief S tap & mid-climb SpaceBar did not hover, reverse, or jump off"),!SawReverseDown);
            if(Flow==1) Test.TestTrue(TEXT("Flow 1 held S smoothly reversed climb-up into slide-down"),SawReverseDown);
            if(Flow==2) Test.TestTrue(TEXT("Flow 2 brief W tap & mid-climb SpaceBar did not brake, hover, reverse, or jump off"),!SawBrake && !SawReverseUp);
            if(Flow==3) Test.TestTrue(TEXT("Flow 3 held W braked smoothly and reversed slide-down into climb-up"),SawBrake && SawReverseUp);
            if(Flow==4) Test.TestTrue(TEXT("Flow 4 YuYao completed Up->Down->Up double mid-climb reversal"),SawReverseDown && SawBrake && SawReverseUp);

            if(bGripAudit)
            {
                Test.AddInfo(FString::Printf(TEXT("REV_AUDIT hz=%d flow=%d frames=%d upHolds=%d slideFrames=%d freeIK=%.3f maxIKStep=%.2f[%s] footStep=%.2f[%s] backIKX=%.2f upGap=%.2f upDepth=%.2f upWrist=%.2f palm=%.1f twist=%.1f"),
                    Hz,Flow,GripAudit.Frames,GripAudit.Holds,GripAudit.SlideFrames,
                    GripAudit.MaxFreeIKOffsetCm,GripAudit.MaxIKStepCm,*GripAudit.WorstIKStepInfo,
                    GripAudit.MaxFootIKStepCm,*GripAudit.WorstFootStepInfo,
                    GripAudit.WorstBackwardIKX,
                    GripAudit.WorstUpHoldGap,GripAudit.WorstUpDepth,GripAudit.WorstUpWristDist,
                    GripAudit.WorstPalmBend,GripAudit.WorstAxialTwist));
                const float StepLimit=(Hz<=30) ? 16.f : 11.f;
                Test.TestTrue(FString::Printf(TEXT("Flow %d free arms zero IK"),Flow),GripAudit.MaxFreeIKOffsetCm<0.01f);
                Test.TestTrue(FString::Printf(TEXT("Flow %d no IK arm snap during reversal"),Flow),GripAudit.MaxIKStepCm<StepLimit);
                Test.TestTrue(FString::Printf(TEXT("Flow %d no foot IK snap during transitions"),Flow),GripAudit.MaxFootIKStepCm<StepLimit);
                Test.TestTrue(FString::Printf(TEXT("Flow %d never yanks arms backward"),Flow),GripAudit.WorstBackwardIKX>-13.5f);
                Test.TestTrue(FString::Printf(TEXT("Flow %d rung palm contact stays clean"),Flow),GripAudit.WorstUpWristDist<3.5f && GripAudit.WorstUpHoldGap<3.0f && GripAudit.WorstUpDepth<2.5f);
                Test.TestTrue(FString::Printf(TEXT("Flow %d wrists avoid extreme kinks"),Flow),GripAudit.WorstPalmBend<85.f && GripAudit.WorstAxialTwist<55.f);
            }
            if(InspectCamera.IsValid()){PC->SetViewTarget(Pawn);InspectCamera->Destroy();InspectCamera.Reset();}

            ++Flow;
            if(Flow>=TotalFlows) return true;
            if(Flow==4)
            {
                for(TActorIterator<AHoloCharacterStand> S(W);S;++S)if(S->CharacterId==TEXT("YuYao"))
                {Pawn->SetActorLocation(S->GetActorLocation()+FVector(60,0,98));Key(EKeys::F,true);break;}
                Stage=2; Frames=0; return false;
            }
            Stage=0; Frames=0; return false;
        }
        Key(EKeys::F,false);
        if(Pawn->GetClass()->GetName()!=TEXT("BP_ZiplineYuYao_C") || PC->IsMoveInputIgnored())return false;
        for(TActorIterator<AHoloCharacterSwitchManager> S(W);S;++S)if(S->IsSwitching())return false;
        Pawn->SetActorLocation(L->Deck(false)+FVector(0,0,Pawn->GetCapsuleComponent()->GetScaledCapsuleHalfHeight()+4.f)); Stage=0; Frames=0; return false;
    }
};
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSoulLadderOriginal,"ZeroAnim.SoulLadder.OriginalRoundTrip",EAutomationTestFlags::ClientContext|EAutomationTestFlags::ProductFilter)
bool FSoulLadderOriginal::RunTest(const FString&)
{
    if(!AutomationOpenMap(TEXT("/Game/SoulLadder/Lvl_SoulLadder")))return false;
    FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FCheckOriginalLadder>(*this)); return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSoulLadderReverse,"ZeroAnim.SoulLadder.BidirectionalReverse",EAutomationTestFlags::ClientContext|EAutomationTestFlags::ProductFilter)
bool FSoulLadderReverse::RunTest(const FString&)
{
    if(!AutomationOpenMap(TEXT("/Game/SoulLadder/Lvl_SoulLadder")))return false;
    FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FCheckBidirectionalReverse>(*this)); return true;
}
#endif
