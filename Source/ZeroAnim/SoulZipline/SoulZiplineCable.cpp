#include "SoulZiplineCable.h"

void FSoulZiplineCable::Reset(float InLength)
{
    Length=FMath::Max(1.f,InLength);
    Accumulator=0;
    for (int32 I=0;I<=Spans;++I)
    {
        const double U=double(I)/Spans;
        Offset[I]=FVector2D(0,-4*85*U*(1-U));
        Velocity[I]=FVector2D::ZeroVector;
    }
}
void FSoulZiplineCable::Advance(float Dt,float LoadDistance,float Weight)
{
    constexpr double Step=1./120.;
    Accumulator+=FMath::Min(Dt,.20f);
    const double Cell=Length/Spans;
    const double C=FMath::Min(6800.,.72*Cell/Step);
    const double Stiffness=FMath::Square(C/Cell);
    const double Gravity=8*85*FMath::Square(C/Length);
    const double LoadIndex=FMath::Clamp(double(LoadDistance/Cell),0.,double(Spans));
    while (Accumulator>=Step)
    {
        for(int32 I=1;I<Spans;++I)
        {
            const double Load=Weight*FMath::Max(0.,1-FMath::Abs(I-LoadIndex));
            const FVector2D Acceleration=(Offset[I-1]+Offset[I+1]-2*Offset[I])*Stiffness
                -1.65*Velocity[I]+FVector2D(260*Load,-Gravity-3900*Load);
            Velocity[I]+=Step*Acceleration;
        }
        for(int32 I=1;I<Spans;++I) Offset[I]+=Step*Velocity[I];
        Accumulator-=Step;
    }
}
FVector2D FSoulZiplineCable::Sample(float Distance) const
{
    if (Length<=0) return FVector2D::ZeroVector;
    const double X=FMath::Clamp(double(Distance/Length)*Spans,0.,double(Spans));
    const int32 I=FMath::Min(FMath::FloorToInt(X),Spans-1);
    const auto A=Offset[FMath::Max(0,I-1)], B=Offset[I], C=Offset[I+1], D=Offset[FMath::Min(Spans,I+2)];
    const double T=X-I;
    return FMath::CubicInterp(B,.5*(C-A),C,.5*(D-B),T);
}

