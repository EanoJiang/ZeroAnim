#if WITH_DEV_AUTOMATION_TESTS

#include "SoulZipline.h"
#include "Animation/AnimSequence.h"
#include "Engine/SkeletalMesh.h"
#include "../HoloCharacterStand.h"
#include "../HoloCharacterSwitchManager.h"
#include "GroomComponent.h"
#include "GroomBindingAsset.h"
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
            UE_LOG(LogTemp,Display,TEXT("Zipline test pass=%d pawn=%s pos=%s mode=%d use=%d busy=%d waiting=%d switching=%d station=%.1f"),Pass,*Soul->GetName(),*Soul->GetActorLocation().ToString(),int(Soul->GetCharacterMovement()->MovementMode.GetValue()),Line->CanUse(Soul),Line->IsBusy(),bWaitingForInput,bSwitching,Line->TrolleyDistance());
        }
        auto* Body=ASoulZipline::PoseMesh(Soul);
        auto* Anim=Cast<USoulZiplineAnimation>(Body->GetAnimInstance());
        if (!Anim && !bSwitching) { Test.AddError(TEXT("Template pawn did not receive Soul's animation instance")); return true; }
        auto Key=[PC](const FKey& InKey,EInputEvent Event)
        {
            PC->InputKey(FInputKeyEventArgs(nullptr,INPUTDEVICEID_NONE,InKey,Event,
                Event==IE_Pressed ? 1.f : 0.f,false,FPlatformTime::Cycles64()));
        };
        if (bSwitching)
        {
            if(!bTappedSwitch)
            {
                for(TActorIterator<AHoloCharacterStand> It(World);It;++It)
                {
                    if(It->CharacterId!=(Pass==3 ? FName(TEXT("YuYao")) : FName(TEXT("Manny")))) continue;
                    Soul->SetActorLocation(It->GetActorLocation()+FVector(70,0,Soul->GetCapsuleComponent()->GetScaledCapsuleHalfHeight()+4.f));
                    Key(EKeys::F,IE_Pressed); bTappedSwitch=true; break;
                }
                return false;
            }
            Key(EKeys::F,IE_Released);
            if(Soul->GetClass()->GetName()!=(Pass==3 ? TEXT("BP_ZiplineYuYao_C") : TEXT("BP_ZiplineManny_C")) || PC->IsMoveInputIgnored()) return false;
            for (TActorIterator<AHoloCharacterSwitchManager> It(World);It;++It) if(It->IsSwitching()) return false;
            Test.TestNotNull(TEXT("Switched character has traversal graph"),Anim);
            if(Pass==3)
            {
                TInlineComponentArray<UGroomComponent*> Grooms(Soul);
                Test.TestEqual(TEXT("Hair, brows, lashes and peach fuzz"),Grooms.Num(),4);
                for(auto* Groom:Grooms)
                {
                    const auto* Head=Cast<USkeletalMeshComponent>(Groom->GetAttachParent());
                    Test.AddInfo(FString::Printf(TEXT("Groom=%s visible=%d hidden=%d head=%s target=%s"),*Groom->GetName(),Groom->IsVisible(),Groom->bHiddenInGame,*GetNameSafe(Head ? Head->GetSkeletalMeshAsset() : nullptr),*GetNameSafe(Groom->BindingAsset ? Groom->BindingAsset->GetTargetSkeletalMesh() : nullptr)));
                    Test.TestTrue(TEXT("Visible groom bound to the animated head"),Groom->IsVisible() && Groom->GroomAsset &&
                        Groom->BindingAsset && Head && Groom->BindingAsset->GetTargetSkeletalMesh()==Head->GetSkeletalMeshAsset());
                }
            }
            Line->ResetAtStart(Soul); bSwitching=bTappedSwitch=false;
            if(Pass==4) return true;
            return false;
        }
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
                for (const ESoulClip Clip : {ESoulClip::TurnLeft, ESoulClip::TurnRight, ESoulClip::Mount, ESoulClip::Ride, ESoulClip::Dismount})
                {
                    UAnimSequence* Sequence=Anim->Sequence(Clip);
                    Test.TestTrue(TEXT("Traversal clip uses the player's target skeleton"), Mesh && Sequence && Sequence->GetSkeleton()==Mesh->GetSkeleton());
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
                PC->SetControlRotation(FRotator(-8,Yaw+(Pass==1 ? 165 : Pass==2 ? -70 : Pass==3 ? 140 : 28),0));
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
            const auto Expected=Pass==1 ? ESoulClip::TurnLeft : Pass==2 ? ESoulClip::TurnRight : ESoulClip::Mount;
            Test.TestTrue(TEXT("Entry branch matches facing"),Anim->RequestedClip==Expected);
            bStarted=true; return false;
        }
        if (Anim->bTraversing)
        {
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
                    FScreenshotRequest::RequestScreenshot(FPaths::Combine(FPaths::ProjectSavedDir(),Pass==3 ? TEXT("SoulZipline/YuYaoRide.png") : Pass==1 ? TEXT("SoulZipline/MannyFront.png") : Pass==2 ? TEXT("SoulZipline/MannySide.png") : TEXT("SoulZipline/MannyRide.png")),false,false);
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
        if(Pass>=3) bSwitching=true;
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
    bool bSwitching=false,bTappedSwitch=false;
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
#endif
