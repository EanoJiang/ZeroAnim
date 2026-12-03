#pragma once
#include "CoreMinimal.h"

// Two transverse degrees of freedom for a tensioned string with fixed anchors.
// Node displacement is in cm, velocity in cm/s, and material distance is measured on the rest spline.
struct FSoulZiplineCable
{
    static constexpr int32 Spans = 40;
    FVector2D Offset[Spans+1]{}, Velocity[Spans+1]{};
    float Length = 0;
    double Accumulator = 0;
    void Reset(float InLength);
    void Advance(float Dt,float LoadDistance,float LoadWeight);
    FVector2D Sample(float Distance) const;
};

