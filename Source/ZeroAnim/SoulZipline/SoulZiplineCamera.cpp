#include "SoulZiplineCamera.h"

#include "Camera/CameraComponent.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/SkeletalMeshComponent.h"
#include "GameFramework/Character.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/SpringArmComponent.h"

USoulZiplineCamera::USoulZiplineCamera()
{
    PrimaryComponentTick.bCanEverTick = true;
    PrimaryComponentTick.TickGroup = TG_PrePhysics;
}

void USoulZiplineCamera::Configure(ACharacter* Soul)
{
    Arm = Soul->FindComponentByClass<USpringArmComponent>();
    UCameraComponent* Lens = Soul->FindComponentByClass<UCameraComponent>();
    if (!Arm || !Lens) return;

    // BP_RenewalPlayer attaches NBCamera to CharacterMesh0. Hun overrides the pivot to Z=180.
    // Use its equivalent capsule-relative origin so the camera never inherits a montage bone rotation.
    const FVector Pivot = Soul->GetMesh()->GetRelativeTransform().TransformPosition(FVector(0,0,180));
    Arm->SetRelativeLocation(Pivot);
    Arm->TargetOffset = FVector::ZeroVector;
    Arm->SocketOffset = FVector(0,75,-40);
    Arm->TargetArmLength = 350.f;
    Arm->bUsePawnControlRotation = true;
    Arm->bEnableCameraLag = true;
    Arm->CameraLagSpeed = 6.f;
    Arm->CameraLagMaxDistance = 300.f;
    Arm->bEnableCameraRotationLag = true;
    Arm->CameraRotationLagSpeed = 30.f;
    Arm->bUseCameraLagSubstepping = true;
    Arm->CameraLagMaxTimeStep = .016667f;
    Arm->bDoCollisionTest = true;
    Arm->AddTickPrerequisiteComponent(this);
    Lens->SetRelativeLocationAndRotation(FVector::ZeroVector,FRotator::ZeroRotator);
    Lens->SetFieldOfView(75.f);
}

void USoulZiplineCamera::TickComponent(float Dt,ELevelTick Type,FActorComponentTickFunction* Tick)
{
    Super::TickComponent(Dt,Type,Tick);
    auto* Soul = Cast<ACharacter>(GetOwner());
    auto* PC = Soul ? Cast<APlayerController>(Soul->GetController()) : nullptr;
    if (!Arm || !PC) return;
    if (PC->PlayerCameraManager) PC->PlayerCameraManager->ViewPitchMax = 45.f;
    // CF_PitchDistance stores zero tangents and constant extrapolation on the two cubic keys.
    const float Pitch = FRotator::NormalizeAxis(PC->GetControlRotation().Pitch);
    const float PitchOffset = -50.f * FMath::SmoothStep(0.f,50.f,Pitch);
    Arm->TargetArmLength = FMath::FInterpTo(Arm->TargetArmLength,350.f+PitchOffset,Dt,3.f);
}

