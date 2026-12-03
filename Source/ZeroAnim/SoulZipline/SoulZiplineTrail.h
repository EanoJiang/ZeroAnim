#pragma once

#include "Components/SceneComponent.h"
#include "SoulZiplineTrail.generated.h"

class UInstancedStaticMeshComponent;

UCLASS()
class USoulZiplineTrail : public USceneComponent
{
    GENERATED_BODY()
public:
    USoulZiplineTrail();
    void Start(USceneComponent* ContactSource);
    void Stop();
    virtual void TickComponent(float Dt,ELevelTick Type,FActorComponentTickFunction* Tick) override;
private:
    struct FChip
    {
        FVector Location, Velocity;
        float Age, Lifetime, Size, Roll;
        int32 Kind;
    };
    UPROPERTY() TObjectPtr<UStaticMesh> Quad;
    UPROPERTY() TArray<TObjectPtr<UMaterialInterface>> Materials;
    UPROPERTY(Transient) TArray<TObjectPtr<UInstancedStaticMeshComponent>> Layers;
    TWeakObjectPtr<USceneComponent> Source;
    TArray<FChip> Particles;
    FVector PreviousSocket;
    float SpawnRemainder = 0;
    int32 Serial = 0;
    FRandomStream Random{17280};
    FVector Contact() const;
};

