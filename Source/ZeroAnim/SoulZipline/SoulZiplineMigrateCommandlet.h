#pragma once

#include "Commandlets/Commandlet.h"
#include "SoulZiplineMigrateCommandlet.generated.h"

UCLASS()
class USoulZiplineMigrateCommandlet : public UCommandlet
{
    GENERATED_BODY()
public:
#if WITH_EDITOR
    virtual int32 Main(const FString& Params) override;
#endif
};
