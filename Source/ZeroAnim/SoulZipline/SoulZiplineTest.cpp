#if WITH_DEV_AUTOMATION_TESTS

#include "SoulZipline.h"
#include "Animation/AnimSequence.h"
#include "Engine/SkeletalMesh.h"
#include "SoulZiplineAnimNotifies.h"
#include "SoulZiplineChooserScenarios.h"
#include "Chooser.h"
#include "Components/StaticMeshComponent.h"
#include "Components/CapsuleComponent.h"
#include "Camera/CameraComponent.h"
#include "Camera/PlayerCameraManager.h"
#include "Camera/CameraActor.h"
#include "GameFramework/SpringArmComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/SplineComponent.h"
#include "Components/SplineMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "EngineUtils.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "InputKeyEventArgs.h"
#include "Misc/AutomationTest.h"
#include "Tests/AutomationCommon.h"
#include "UnrealClient.h"

namespace
{
class FCheckZiplineRides final : public IAutomationLatentCommand
{
public:
    explicit FCheckZiplineRides(FAutomationTestBase& InTest) : Test(InTest) {}
    bool Update() override
    {
        if (FPlatformTime::Seconds()-Started>140)
        {
            Test.AddError(TEXT("Timed out waiting for the three playable zipline traversals")); return true;
        }
        UWorld* World=nullptr;
        for (const auto& C : GEngine->GetWorldContexts())
            if (C.World() && C.World()->IsGameWorld() && C.World()->GetName().EndsWith(TEXT("Lvl_SoulZipline"))) World=C.World();
        if (!World) return false;
        auto* PC=World->GetFirstPlayerController();
        auto* Soul=PC ? Cast<ACharacter>(PC->GetPawn()) : nullptr;
        TActorIterator<ASoulZipline> Lines(World);
        if (!Soul || !Lines) return false;
        auto* Line=*Lines;
        if (FPlatformTime::Seconds()-LastDiagnostic>6.)
        {
            LastDiagnostic=FPlatformTime::Seconds();
            UE_LOG(LogTemp,Display,TEXT("Zipline test pass=%d pawn=%s pos=%s mode=%d use=%d busy=%d waiting=%d station=%.1f"),Pass,*Soul->GetName(),*Soul->GetActorLocation().ToString(),int(Soul->GetCharacterMovement()->MovementMode.GetValue()),Line->CanUse(Soul),Line->IsBusy(),bWaitingForInput,Line->TrolleyDistance());
        }
        auto* Body=ASoulZipline::PoseMesh(Soul);
        auto* Anim=Cast<USoulZiplineAnimation>(Body->GetAnimInstance());
        if (!Anim) { Test.AddError(TEXT("Template pawn did not receive Soul's animation instance")); return true; }
        auto Key=[PC](const FKey& InKey,EInputEvent Event)
        {
            PC->InputKey(FInputKeyEventArgs(nullptr,INPUTDEVICEID_NONE,InKey,Event,
                Event==IE_Pressed ? 1.f : 0.f,false,FPlatformTime::Cycles64()));
        };
        if (bWaitingForInput)
        {
            if (!Line->IsBusy()) return false;
            Key(EKeys::SpaceBar,IE_Released);
            Test.TestTrue(TEXT("Space enters the mount branch"),Anim->RequestedClip==ESoulClip::Mount);
            bStarted=true; bWaitingForInput=false;
        }
        if (bResetPressed)
        {
            Key(EKeys::R,IE_Released);
            bResetPressed=false;
        }
        if (!bStarted)
        {
            if (!Line->CanUse(Soul)) return false;
            if (Pass==0)
            {
                if(!bCapturedUI && FParse::Param(FCommandLine::Get(),TEXT("ZiplineCapture")))
                {
                    bCapturedUI=true;
                    FScreenshotRequest::RequestScreenshot(FPaths::Combine(FPaths::ProjectSavedDir(),TEXT("SoulZipline/Interact.png")),true,false);
                    return false;
                }
                TInlineComponentArray<USplineMeshComponent*> Pieces(Line);
                Test.TestEqual(TEXT("Houjie rope segments"),Pieces.Num(),162);
                Test.TestTrue(TEXT("The level uses the authored zipline Blueprint"), Line->GetClass()->GetPathName()==TEXT("/Game/SoulZipline/Blueprints/BP_SoulZipline.BP_SoulZipline_C"));
                for (const FName Hook : {FName(TEXT("ZiplineTick")), FName(TEXT("UpdateZiplineAbility")), FName(TEXT("StartTraversal")), FName(TEXT("Step")), FName(TEXT("Release"))})
                    Test.TestTrue(FString::Printf(TEXT("Blueprint implements %s"), *Hook.ToString()), Line->GetClass()->IsFunctionImplementedInScript(Hook));
                const USkeletalMesh* Mesh = Body->GetSkeletalMeshAsset();
                Test.TestTrue(TEXT("Uses the original template Manny mesh"), Mesh && Mesh->GetPathName()==TEXT("/Game/Characters/Mannequins/Meshes/SKM_Manny_Simple.SKM_Manny_Simple"));
                if (!Test.TestNotNull(TEXT("Placed zipline has a phase chooser"), Line->PhaseChooser.Get())) return true;
                for (TActorIterator<AActor> It(World); It; ++It)
                {
                    const FString Name = It->GetName();
                    bool bLegacy = Name.Contains(TEXT("Holo")) || Name.Contains(TEXT("YuYao"));
                    for (const UClass* Class = It->GetClass(); Class; Class = Class->GetSuperClass())
                    {
                        const FString ClassName = Class->GetName();
                        bLegacy |= ClassName.Contains(TEXT("Holo")) || ClassName.Contains(TEXT("YuYao"));
                    }
                    if (bLegacy) Test.AddError(FString::Printf(TEXT("Unexpected legacy actor %s"), *It->GetPathName()));
                }
                Test.TestTrue(TEXT("Cooked spline length"), FMath::IsNearlyEqual(Line->Cable->GetSplineLength(),9673.893f,0.2f));
                Test.TestTrue(TEXT("Manny is the initial player"),Soul->GetClass()->GetName()==TEXT("BP_ZiplineManny_C"));
                const auto* Arm=Soul->FindComponentByClass<USpringArmComponent>();
                const auto* Lens=Soul->FindComponentByClass<UCameraComponent>();
                Test.TestTrue(TEXT("PBZ shoulder camera"),Arm && Lens && FMath::IsNearlyEqual(Lens->FieldOfView,75.f)
                    && Arm->SocketOffset.Equals(FVector(0,75,-40)) && FMath::IsNearlyEqual(Arm->TargetArmLength,350.f,1.f)
                    && FMath::IsNearlyEqual(Arm->CameraLagSpeed,6.f) && FMath::IsNearlyEqual(Arm->CameraRotationLagSpeed,30.f));
            }
            const float Yaw=Line->Cable->GetDirectionAtSplinePoint(0,ESplineCoordinateSpace::World).Rotation().Yaw;
            Soul->SetActorRotation(FRotator(0,Yaw+(Pass==1 ? 90 : Pass==2 ? -90 : 0),0));
            if (FParse::Param(FCommandLine::Get(),TEXT("ZiplineCapture")))
                PC->SetControlRotation(FRotator(-8,Yaw+(Pass==1 ? 165 : Pass==2 ? -70 : 28),0));
            if(Pass>0 && FParse::Param(FCommandLine::Get(),TEXT("ZiplineCapture")))
            {
                InspectCamera=World->SpawnActor<ACameraActor>();
                InspectCamera->AttachToActor(Soul,FAttachmentTransformRules::SnapToTargetNotIncludingScale);
                const FVector From=Pass==2 ? FVector(45,355,79) : FVector(320,100,86);
                InspectCamera->SetActorRelativeLocation(From);
                InspectCamera->SetActorRelativeRotation((FVector(20,0,73)-From).Rotation());
                InspectCamera->GetCameraComponent()->SetFieldOfView(50);
                PC->SetViewTarget(InspectCamera.Get());
            }
            InitialCollision=Soul->GetCapsuleComponent()->GetCollisionResponseToChannel(ECC_WorldDynamic);
            if (Pass==0)
            {
                Key(EKeys::SpaceBar,IE_Pressed);
                bWaitingForInput=true;
                return false;
            }
            if (!Test.TestTrue(TEXT("Player can activate line"),Line->Interact(Soul))) return true;
            Test.TestFalse(TEXT("A second interaction cannot restart an active traversal"),Line->Interact(Soul));
            const auto Expected=Pass==1 ? ESoulClip::TurnLeft : ESoulClip::TurnRight;
            Test.TestTrue(TEXT("Entry branch matches facing"),Anim->RequestedClip==Expected);
            bStarted=true; return false;
        }
        if (Anim->bTraversing)
        {
            const auto* Action = Line->GetActiveAction();
            if (!Test.TestNotNull(TEXT("Traversal has an active action"), Action)) return true;
            if (!Test.TestTrue(TEXT("Traversal displays the chosen clip"), Anim->GetCurrentSequence() == Action->Clip)) return true;
            if(Anim->GripWeight>=.999f)
            {
                for(int32 I=0;I<2;++I)
                {
                    const FTransform Hand=Body->GetSocketTransform(I==0 ? TEXT("hand_l") : TEXT("hand_r"));
                    const FVector Center=Hand.TransformPosition(Anim->PalmOffset(I!=0));
                    MaxGripDistance=FMath::Max(MaxGripDistance,FVector::Dist(Center,Line->GripPoint(I!=0)));
                }
                auto* Trolley=Line->FindComponentByTag(UStaticMeshComponent::StaticClass(),TEXT("RopeTrolley"));
                if(Trolley) MaxRailGap=FMath::Max(MaxRailGap,FVector::Dist(CastChecked<UStaticMeshComponent>(Trolley)->GetComponentLocation(),Line->Rail(Line->TrolleyDistance())));
                ++Samples;
            }
            if (FParse::Param(FCommandLine::Get(),TEXT("ZiplineCompare")))
            {
                const auto Vec=[](const FVector& V){ return FString::Printf(TEXT("%.6f,%.6f,%.6f"),V.X,V.Y,V.Z); };
                UE_LOG(LogTemp,Display,TEXT("ZIP_SAMPLE %d %d %.8f %.8f %.8f %d %s %s %s %s %s %s"),
                    Pass,int(Anim->RequestedClip),Anim->RequestedTime,Anim->GripWeight,Line->TrolleyDistance(),
                    int(Soul->GetCharacterMovement()->MovementMode.GetValue()),*Vec(Soul->GetActorLocation()),
                    *Vec(Line->GripPoint(true)),*Vec(Body->GetSocketLocation(TEXT("hand_l"))),*Vec(Body->GetSocketLocation(TEXT("hand_r"))),
                    *Vec(PC->PlayerCameraManager->GetCameraLocation()),*Vec(Line->Rail(4500)));
            }
            bMount |= Anim->RequestedClip==ESoulClip::Mount;
            if (Anim->RequestedClip==ESoulClip::Ride && Anim->RequestedTime>1.f)
            {
                if (!bRide && FParse::Param(FCommandLine::Get(),TEXT("ZiplineCapture")))
                    FScreenshotRequest::RequestScreenshot(FPaths::Combine(FPaths::ProjectSavedDir(),Pass==1 ? TEXT("SoulZipline/MannyFront.png") : Pass==2 ? TEXT("SoulZipline/MannySide.png") : TEXT("SoulZipline/MannyRide.png")),false,false);
                bRide=true;
            }
            bEnd |= Anim->RequestedClip==ESoulClip::Dismount;
            return false;
        }
        Test.TestTrue(TEXT("Mount, sustained ride and dismount were sampled"),bMount && bRide && bEnd);
        Test.TestTrue(FString::Printf(TEXT("Maximum palm-to-handle error (%.2f cm)"),MaxGripDistance),MaxGripDistance<1.0 && Samples>5);
        Test.TestTrue(TEXT("Control returned to the player"),!PC->IsMoveInputIgnored() && !Line->IsBusy());
        Test.TestTrue(TEXT("Collision response restored"),Soul->GetCapsuleComponent()->GetCollisionResponseToChannel(ECC_WorldDynamic)==InitialCollision);
        Test.TestTrue(TEXT("Walking on the lower platform"),Soul->GetCharacterMovement()->IsMovingOnGround());
        const FVector End=Line->Cable->GetLocationAtDistanceAlongSpline(Line->Cable->GetSplineLength(),ESplineCoordinateSpace::World);
        Test.TestTrue(TEXT("Landed beyond the end anchor"),FVector::DotProduct(Soul->GetActorLocation()-End,Soul->GetActorForwardVector())>240);
        Test.AddInfo(FString::Printf(TEXT("Pass %d completed. Maximum grip distance %.2f cm"),Pass+1,MaxGripDistance));
        Test.TestTrue(TEXT("Trolley follows the simulated contact point"),MaxRailGap<.25);
        if(InspectCamera.IsValid()){PC->SetViewTarget(Soul);InspectCamera->Destroy();InspectCamera.Reset();}
        ++Pass;
        if (Pass == 3) return true;
        Key(EKeys::R,IE_Pressed);
        bResetPressed=true;
        bStarted=bMount=bRide=bEnd=false;
        MaxGripDistance=0; MaxRailGap=0; Samples=0;
        return false;
    }
private:
    TWeakObjectPtr<ACameraActor> InspectCamera;
    FAutomationTestBase& Test;
    double Started=FPlatformTime::Seconds(),LastDiagnostic=0;
    int32 Pass=0;
    double MaxGripDistance=0,MaxRailGap=0;
    int32 Samples=0;
    bool bCapturedUI=false;
    bool bStarted=false,bMount=false,bRide=false,bEnd=false,bWaitingForInput=false,bResetPressed=false;
    ECollisionResponse InitialCollision=ECR_Block;
};
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSoulZiplineRoundTrip,"ZeroAnim.SoulZipline.RoundTrip",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FSoulZiplineRoundTrip::RunTest(const FString&)
{
    if (!AutomationOpenMap(TEXT("/Game/SoulZipline/Lvl_SoulZipline"))) return false;
    FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FCheckZiplineRides>(*this));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSoulZiplineChooserAssets, "ZeroAnim.SoulZipline.ChooserAssets",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)

bool FSoulZiplineChooserAssets::RunTest(const FString&)
{
    const auto* Table = LoadObject<UChooserTable>(nullptr, TEXT("/Game/SoulZipline/Data/CHT_SoulZipline.CHT_SoulZipline"));
    if (!TestNotNull(TEXT("Zipline phase chooser"), Table)) return false;
    TestEqual(TEXT("Root chooser filters only QueryPhase"), Table->ColumnsStructs.Num(), 1);
#if WITH_EDITORONLY_DATA
    TestEqual(TEXT("Root chooser has Entry nested + Mount/Ride/Dismount rows"), Table->ResultsStructs.Num(), 4);
    TestEqual(TEXT("Entry nested chooser registered in NestedObjects"), Table->NestedObjects.Num(), 1);
    const auto* EntrySub = Table->NestedObjects.IsEmpty() ? nullptr : Cast<UChooserTable>(Table->NestedObjects[0].Get());
    TestTrue(TEXT("Nested Entry table is bound to root"), EntrySub && EntrySub->RootChooser == Table && EntrySub->ColumnsStructs.Num() == 1);
#endif
    TSet<const UZiplineActionAsset*> Actions;
    for (const auto& Probe : SoulZipline::ChooserScenarios)
    {
        const auto* Action = UZiplineActionAsset::Choose(Table, Probe.Context());
        const FString Label = FString::Printf(TEXT("Phase %d, yaw %.2f -> %s"), int(Probe.Phase), Probe.Yaw, Probe.Expected);
        if (!TestNotNull(Label, Action)) continue;
        TestEqual(Label, Action->ActionId, FName(Probe.Expected));
        TestEqual(Label + TEXT(" clip phase"), StaticEnum<ESoulClip>()->GetNameStringByValue(int64(Action->Phase)), FString(Probe.Expected));
        Actions.Add(Action);
    }
    TestEqual(TEXT("Distinct actions"), Actions.Num(), 5);

    const auto* Manny = LoadObject<USkeletalMesh>(nullptr, TEXT("/Game/Characters/Mannequins/Meshes/SKM_Manny_Simple.SKM_Manny_Simple"));
    if (!TestNotNull(TEXT("Manny mesh"), Manny) || !TestNotNull(TEXT("Manny skeleton"), Manny->GetSkeleton())) return false;
    const UClass* Blueprint = LoadClass<ASoulZipline>(nullptr, TEXT("/Game/SoulZipline/Blueprints/BP_SoulZipline.BP_SoulZipline_C"));
    if (!TestNotNull(TEXT("Zipline Blueprint class"), Blueprint)) return false;
    TestTrue(TEXT("Blueprint defaults to CHT_SoulZipline"), Blueprint->GetDefaultObject<ASoulZipline>()->PhaseChooser == Table);

    TSet<const UAnimSequence*> GripClips;
    const FName Grip(TEXT("IK_ZiplineGrip"));
    for (const auto* Action : Actions)
    {
        const auto* Source = Action->Source.Get();
        const auto* Clip = Action->Clip.Get();
        const FString Label = Action->ActionId.ToString();
        if (!TestNotNull(Label + TEXT(" source"), Source) || !TestNotNull(Label + TEXT(" display clip"), Clip)) continue;
        TestTrue(Label + TEXT(" Manny skeleton"), Clip->GetSkeleton() == Manny->GetSkeleton());
        TestEqual(Label + TEXT(" Manny retarget"), Clip->GetName(), FString(TEXT("Manny_")) + Source->GetName());

        const bool bMount = Action->Phase == ESoulClip::Mount;
        const bool bRide = Action->Phase == ESoulClip::Ride;
        const bool bEnd = Action->Phase == ESoulClip::Dismount;
        TestEqual(Label + TEXT(" looping"), Action->bLooping, bRide);
        const float Duration = bMount ? 1.6666666f : bRide ? 5.6666665f : bEnd ? 2.35f : .6f;
        TestEqual(Label + TEXT(" duration"), Action->Duration, Duration);
        TestEqual(Label + TEXT(" blend"), Action->BlendIn, bRide ? .50f : bEnd ? .25f : .20f);
        float MaxRateError = 0.f;
        for (int32 I = 0; I <= 240; ++I)
        {
            const float T = Duration * I / 240.f;
            float Expected = bRide ? 1.4f : 1.f;
            if (bMount) Expected += .15f * FMath::SmoothStep(.2796726f, .51360387f, T);
            if (bEnd) Expected += .1f * (FMath::SmoothStep(.3f, .6f, T) - FMath::SmoothStep(.6f, 1.5f, T));
            MaxRateError = FMath::Max(MaxRateError, FMath::Abs(Expected - Action->EvalRate(T)));
        }
        TestTrue(Label + TEXT(" source clock rate"), MaxRateError < 1.e-3f);

        float Begin, End;
        TestEqual(Label + TEXT(" warp state"), Action->FindWarpWindow(Begin, End), bMount || bEnd);
        if (bMount || bEnd)
        {
            TestTrue(Label + TEXT(" warp start"), FMath::IsNearlyEqual(Begin, bMount ? .40604663f : .10207611f, 1.e-5f));
            TestTrue(Label + TEXT(" warp end"), FMath::IsNearlyEqual(End, bMount ? 1.097084f : .80761003f, 1.e-5f));
        }
        int32 Events = 0, CancelWindows = 0;
        for (const FAnimNotifyEvent& Event : Source->Notifies)
        {
            const auto* Notify = Cast<UAnimNotify_ZiplineEvent>(Event.Notify);
            if (!Notify) continue;
            ++Events;
            if (Notify->bEnableCancelWindow)
            {
                ++CancelWindows;
                TestTrue(TEXT("Cancel opens on dismount interrupt marker"), Notify->Kind == EZiplineEventKind::Marker &&
                    Notify->EventName == TEXT("CharacterState.SpecialMove.Interrupt.Cancel") &&
                    FMath::IsNearlyEqual(Event.GetTime(), .97021943f, 1.e-5f));
            }
        }
        TestEqual(Label + TEXT(" event count"), Events, bMount ? 3 : bRide ? 2 : bEnd ? 10 : 1);
        TestEqual(Label + TEXT(" cancel window count"), CancelWindows, bEnd ? 1 : 0);
        if (!bMount && !bRide && !bEnd) continue;
        for (const UAnimSequence* Sequence : {Source, Clip})
        {
            GripClips.Add(Sequence);
            const FString Name = Sequence->GetName();
            TestTrue(Name + TEXT(" has grip curve"), Sequence->HasCurveData(Grip, false));
            float CompressedError = 0.f;
#if WITH_EDITOR
            float RawError = 0.f;
#endif
            for (int32 I = 0; I <= 240; ++I)
            {
                const float T = Sequence->GetPlayLength() * I / 240.f;
                const float Expected = bMount ? FMath::SmoothStep(.81f, 1.097084f, T) :
                    bEnd ? 1.f - FMath::SmoothStep(.025f, .16f, T) : 1.f;
                const FAnimExtractContext Context{double(T)};
                CompressedError = FMath::Max(CompressedError, FMath::Abs(Sequence->EvaluateCurveData(Grip, Context, false) - Expected));
#if WITH_EDITOR
                RawError = FMath::Max(RawError, FMath::Abs(Sequence->EvaluateCurveData(Grip, Context, true) - Expected));
#endif
            }
#if WITH_EDITOR
            TestTrue(Name + TEXT(" raw grip error"), RawError < 1.e-3f);
#endif
            TestTrue(Name + TEXT(" compressed grip error"), CompressedError < .01f);
        }
    }
    TestEqual(TEXT("Start, loop and end grip curves on Hun and Manny"), GripClips.Num(), 6);
    return !HasAnyErrors();
}
#endif
