#pragma once

#include "Components/ActorComponent.h"
#include "SoulZiplineCamera.generated.h"

class ACharacter;
class USpringArmComponent;

UCLASS()
class USoulZiplineCamera : public UActorComponent
{
    GENERATED_BODY()
public:
    USoulZiplineCamera();
    void Configure(ACharacter* Character);
    virtual void TickComponent(float DeltaSeconds,ELevelTick TickType,FActorComponentTickFunction* TickFunction) override;
private:
    UPROPERTY(Transient) TObjectPtr<USpringArmComponent> Arm;
};

