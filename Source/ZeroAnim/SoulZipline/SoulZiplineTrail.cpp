#include "SoulZiplineTrail.h"

#include "Camera/PlayerCameraManager.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/PlayerController.h"
#include "Materials/MaterialInterface.h"
#include "UObject/ConstructorHelpers.h"

USoulZiplineTrail::USoulZiplineTrail()
{
    PrimaryComponentTick.bCanEverTick = true;
    PrimaryComponentTick.bStartWithTickEnabled = false;
    PrimaryComponentTick.TickGroup = TG_PostUpdateWork;
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Plane(TEXT("/Engine/BasicShapes/Plane.Plane"));
    Quad = Plane.Object;
    for (const TCHAR* Name : {TEXT("M_WoodChips"),TEXT("M_Dust"),TEXT("M_Embers")})
    {
        ConstructorHelpers::FObjectFinder<UMaterialInterface> Asset(*FString::Printf(TEXT("/Game/SoulZipline/Effects/%s.%s"),Name,Name));
        Materials.Add(Asset.Object);
    }
}
FVector USoulZiplineTrail::Contact() const
{
    // Friction is generated at the wheel contact.
    return Source->GetComponentTransform().TransformPosition(FVector(0,0,3.3));
}
void USoulZiplineTrail::Start(USceneComponent* ContactSource)
{
    if (!ContactSource || !Quad || Materials.Contains(nullptr)) return;
    if (Layers.IsEmpty())
    {
        for (const auto& Material : Materials)
        {
            auto* Layer = NewObject<UInstancedStaticMeshComponent>(GetOwner());
            Layer->SetupAttachment(this);
            Layer->SetStaticMesh(Quad);
            Layer->SetMaterial(0,Material);
            Layer->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            Layer->SetCastShadow(false);
            Layer->SetNumCustomDataFloats(3);
            Layer->RegisterComponent();
            Layers.Add(Layer);
        }
    }
    Source=ContactSource;
    PreviousSocket=Contact();
    SpawnRemainder=0;
    SetComponentTickEnabled(true);
}
void USoulZiplineTrail::Stop() { Source.Reset(); }
void USoulZiplineTrail::TickComponent(float Dt,ELevelTick Type,FActorComponentTickFunction* Tick)
{
    Super::TickComponent(Dt,Type,Tick);
    if (Source.IsValid())
    {
        const FVector Now=Contact();
        SpawnRemainder+=FMath::Min(Dt,.1f)*46.f;
        const int32 Count=FMath::FloorToInt(SpawnRemainder);
        SpawnRemainder-=Count;
        for (int32 I=0;I<Count;++I)
        {
            const int32 Kind=(++Serial%7==0) ? 2 : (Serial%3==0 ? 1 : 0);
            const FVector Origin=FMath::Lerp(PreviousSocket,Now,(I+1.f)/Count);
            const FVector Velocity=Random.VRand()*Random.FRandRange(22,85)+FVector::UpVector*Random.FRandRange(15,70);
            Particles.Add({Origin,Velocity,0,float(Random.FRandRange(.16f,.38f)),
                float(Kind==1 ? Random.FRandRange(11,20) : Random.FRandRange(3,7)),float(Random.FRandRange(-PI,PI)),Kind});
        }
        PreviousSocket=Now;
    }
    int32 Used[3]={};
    const auto* PC=GetWorld()->GetFirstPlayerController();
    const FVector Eye=PC && PC->PlayerCameraManager ? PC->PlayerCameraManager->GetCameraLocation() : GetComponentLocation();
    for(int32 I=Particles.Num()-1;I>=0;--I)
    {
        auto& Chip=Particles[I];
        Chip.Age+=Dt;
        if(Chip.Age>=Chip.Lifetime){Particles.RemoveAtSwap(I);continue;}
        if(Chip.Kind==0) Chip.Velocity.Z-=650*Dt;
        Chip.Location+=Chip.Velocity*Dt;
        const float Age=Chip.Age/Chip.Lifetime;
        const float Size=Chip.Size*(Chip.Kind==1 ? 1+Age : 1);
        const FQuat Facing=FRotationMatrix::MakeFromZ((Eye-Chip.Location).GetSafeNormal()).ToQuat()*FQuat(FVector::UpVector,Chip.Roll+Age);
        auto* Layer=Layers[Chip.Kind].Get();
        const FTransform Transform(Facing,Chip.Location,FVector(Size*.01));
        const int32 Slot=Used[Chip.Kind]++;
        if (Slot<Layer->GetInstanceCount()) Layer->UpdateInstanceTransform(Slot,Transform,true,false,true);
        else Layer->AddInstance(Transform,true);
        const int32 Columns=Chip.Kind==1 ? 8 : Chip.Kind==2 ? 2 : 1;
        const int32 Rows=Chip.Kind==1 ? 4 : Chip.Kind==2 ? 2 : 1;
        const int32 Frame=FMath::Min(Columns*Rows-1,int32(Age*Columns*Rows));
        Layer->SetCustomDataValue(Slot,0,float(Frame%Columns)/Columns);
        Layer->SetCustomDataValue(Slot,1,float(Frame/Columns)/Rows);
        Layer->SetCustomDataValue(Slot,2,(1-Age)*(Chip.Kind==1 ? .45f : 1.f),false);
    }
    for (int32 Kind=0;Kind<Layers.Num();++Kind)
    {
        auto* Layer=Layers[Kind].Get();
        while (Layer->GetInstanceCount()>Used[Kind]) Layer->RemoveInstance(Layer->GetInstanceCount()-1);
        if (Used[Kind]) Layer->MarkRenderStateDirty();
    }
    if(!Source.IsValid() && Particles.IsEmpty()) SetComponentTickEnabled(false);
}

