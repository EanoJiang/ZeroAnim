#pragma once

#include "Commandlets/Commandlet.h"
#include "SoulLadderMigrateCommandlet.generated.h"

UCLASS()
class USoulLadderMigrateCommandlet : public UCommandlet
{
    GENERATED_BODY()
public:
#if WITH_EDITOR
    virtual int32 Main(const FString& Params) override;
#endif
};
