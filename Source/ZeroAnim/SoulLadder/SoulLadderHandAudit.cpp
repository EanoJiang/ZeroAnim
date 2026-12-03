#if WITH_DEV_AUTOMATION_TESTS
#include "SoulLadderHandAudit.h"
#include "SoulLadder.h"
#include "StaticMeshResources.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "GameFramework/Character.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "Rendering/SkinWeightVertexBuffer.h"

void FLadderHandVertices::Bind(USkeletalMeshComponent* Skin)
{
    const auto& Ref=Skin->GetSkeletalMeshAsset()->GetRefSkeleton();
    const auto& LOD=Skin->GetSkeletalMeshRenderData()->LODRenderData[0];
    auto* Weights=Skin->GetSkinWeightBuffer(0);
    const int Hands[]={Ref.FindBoneIndex(TEXT("hand_l")),Ref.FindBoneIndex(TEXT("hand_r"))};
    for(int Side=0;Side<2;++Side)
    {
        auto& V=Indices[Side];V.Reset();Triangles[Side].Reset();
        TMap<int32,int32> Remap;
        for(const auto& Section:LOD.RenderSections)
        {
            for(uint32 J=0;J<Section.NumVertices;++J)
            {
                const int32 I=Section.BaseVertexIndex+J;
                uint32 Inside=0,Total=0;
                for(int32 K=0;K<Section.MaxBoneInfluences;++K)
                {
                    uint16 W=Weights->GetBoneWeight(I,K);if(!W)continue;
                    const int32 Bone=Section.BoneMap[Weights->GetBoneIndex(I,K)];
                    Total+=W;
                    if(Bone==Hands[Side] || Ref.BoneIsChildOf(Bone,Hands[Side]))Inside+=W;
                }
                if(Total && Inside*2>=Total){Remap.Add(I,V.Num());V.Add(I);}
            }
        }
        const auto* IB=LOD.MultiSizeIndexContainer.GetIndexBuffer();
        for(int32 I=0;I+2<IB->Num();I+=3)
        {
            const int32* A=Remap.Find(IB->Get(I));const int32* B=Remap.Find(IB->Get(I+1));const int32* C=Remap.Find(IB->Get(I+2));
            if(A && B && C)Triangles[Side].Emplace(*A,*B,*C);
        }
    }
}
void FLadderHandVertices::Read(USkeletalMeshComponent* Skin,TArray<FVector> (&Out)[2]) const
{
    const auto& LOD=Skin->GetSkeletalMeshRenderData()->LODRenderData[0];
    auto* Weights=Skin->GetSkinWeightBuffer(0);
    TArray<FMatrix44f> Matrices; Skin->CacheRefToLocalMatrices(Matrices);
    for(int I=0;I<2;++I)
    {
        Out[I].Reset(Indices[I].Num());
        for(int32 V:Indices[I])
            Out[I].Add(FVector(USkinnedMeshComponent::GetSkinnedVertexPosition(Skin,V,LOD,*Weights,Matrices)));
    }
}

void FLadderBarSurface::Build(const UStaticMesh* Mesh)
{
    const auto& LOD=Mesh->GetRenderData()->LODResources[0];
    const auto IB=LOD.IndexBuffer.GetArrayView();
    for(int K=0;K<121;++K)
    {
        auto& Edges=Slice[K];Edges.Reset();
        const double Y=-30.+K*.5+.00013;
        for(int I=0;I+2<IB.Num();I+=3)
        {
            FVector V[3];
            for(int J=0;J<3;++J)
            {
                const auto Q=LOD.VertexBuffers.PositionVertexBuffer.VertexPosition(IB[I+J]);
                V[J]=FVector(-Q.Y,Q.X,Q.Z);
            }
            FVector2D Hit[2];int Count=0;
            for(int J=0;J<3;++J)
            {
                const auto A=V[J],B=V[(J+1)%3];if((A.Y-Y)*(B.Y-Y)>=0)continue;
                const auto P=FMath::Lerp(A,B,(Y-A.Y)/(B.Y-A.Y));
                if(P.X<-13 || P.X>1 || P.Z<0 || P.Z>13)break;
                if(Count<2)Hit[Count++]=FVector2D(P.X,P.Z);
            }
            if(Count==2 && !Hit[0].Equals(Hit[1],.0001))Edges.Add({Hit[0],Hit[1]});
        }
        TArray<FVector2D> Pts,Hull;
        for(const auto& E:Edges){Pts.Add(E.A);Pts.Add(E.B);}
        Pts.Sort([](const FVector2D& A,const FVector2D& B){return A.X==B.X?A.Y<B.Y:A.X<B.X;});
        const auto Half=[&](bool Reverse)
        {
            int32 Start=Hull.Num();
            for(int J=0;J<Pts.Num();++J)
            {
                auto P=Pts[Reverse?Pts.Num()-1-J:J];
                while(Hull.Num()>=Start+2 && FVector2D::CrossProduct(Hull.Last()-Hull[Hull.Num()-2],P-Hull.Last())<=1.e-8)Hull.Pop(EAllowShrinking::No);
                Hull.Add(P);
            }
            if(Hull.Num()>Start)Hull.Pop(EAllowShrinking::No);
        };
        Half(false);Half(true);Edges.Reset();
        for(int J=0;J<Hull.Num();++J)if(!Hull[J].Equals(Hull[(J+1)%Hull.Num()],.0001))Edges.Add({Hull[J],Hull[(J+1)%Hull.Num()]});
    }
}
double FLadderBarSurface::Distance(FVector P) const
{
    const auto& Edges=Slice[FMath::Clamp(FMath::RoundToInt((P.Y+30)*2),0,120)];
    bool Inside=false;double D2=1e6;
    const FVector2D Q(P.X,P.Z);
    for(const auto& E:Edges)
    {
        const auto AB=E.B-E.A;
        const double T=FMath::Clamp(FVector2D::DotProduct(Q-E.A,AB)/AB.SizeSquared(),0.,1.);
        D2=FMath::Min(D2,(Q-(E.A+T*AB)).SizeSquared());
        if((E.A.Y>Q.Y)!=(E.B.Y>Q.Y) && Q.X<E.A.X+(Q.Y-E.A.Y)*AB.X/AB.Y)Inside=!Inside;
    }
    return (Inside?-1.:1.)*FMath::Sqrt(D2);
}

void FLadderGripAudit::Bind(ASoulLadder* Ladder,USkeletalMeshComponent* Skin)
{
    SkinVertices.Bind(Skin);
    Surface[0].Build(Ladder->SectionMesh);
    Surface[1].Build(Ladder->TopMesh);
    bHasPrev=false; PrevTimeline=NAME_None;
    PrevIKOffset[0]=PrevIKOffset[1]=FVector::ZeroVector;
    PrevFootIKOffset[0]=PrevFootIKOffset[1]=FVector::ZeroVector;
    MaxFreeIKOffsetCm=MaxIKStepCm=WorstBackwardIKX=MaxFootIKStepCm=0;
    WorstIKStepInfo.Reset(); WorstFootStepInfo.Reset();
    WorstUpDepth=WorstUpHoldGap=WorstUpWristDist=MaxUpHoldZPullCm=0;
    MaxSlideLeftX=-9999.f; WorstSlideRightXErr=WorstSlideRightYErr=0;
    WorstPalmBend=WorstAxialTwist=0;
    Holds=StartHolds=EndHolds=SlideFrames=Frames=0;
}

void FLadderGripAudit::Measure(ASoulLadder* Ladder,USkeletalMeshComponent* Skin,int Trip)
{
    const auto* A=CastChecked<USoulLadderAnimation>(Skin->GetAnimInstance());
    TArray<FVector> Points[2]; SkinVertices.Read(Skin,Points);
    const FTransform LadderXf=Ladder->GetActorTransform();
    const FTransform ToLadder=Skin->GetComponentTransform().GetRelativeTransform(LadderXf);
    ++Frames;

    FVector WristLadder[2];
    for(int Side=0;Side<2;++Side)
    {
        const FName HandName=Side?TEXT("hand_r"):TEXT("hand_l");
        WristLadder[Side]=LadderXf.InverseTransformPosition(Skin->GetSocketLocation(HandName));

        const FVector IKOff=A->LastIKOffsetLadder[Side];
        const float Att=A->LastAttachWeight[Side];
        if(Att<=KINDA_SMALL_NUMBER)
        {
            MaxFreeIKOffsetCm=FMath::Max(MaxFreeIKOffsetCm,float(IKOff.Size()));
        }
        WorstBackwardIKX=FMath::Min(WorstBackwardIKX,float(IKOff.X));
        if(bHasPrev && PrevTimeline==Ladder->TimelineName)
        {
            const float Step=float(FVector::Dist(IKOff,PrevIKOffset[Side]));
            if(Step>MaxIKStepCm)
            {
                MaxIKStepCm=Step;
                WorstIKStepInfo=FString::Printf(TEXT("%s@%.3f s=%d r=%d w=%.2f (%.1f,%.1f,%.1f)->(%.1f,%.1f,%.1f)"),
                    *Ladder->TimelineName.ToString(),Ladder->SourceTime,Side,A->LastActiveRung[Side],Att,
                    PrevIKOffset[Side].X,PrevIKOffset[Side].Y,PrevIKOffset[Side].Z,IKOff.X,IKOff.Y,IKOff.Z);
            }
        }
        PrevIKOffset[Side]=IKOff;

        const FVector FootOff=A->LastFootIKOffsetLadder[Side];
        if(bHasPrev && PrevTimeline==Ladder->TimelineName)
        {
            const float FStep=float(FVector::Dist(FootOff,PrevFootIKOffset[Side]));
            if(FStep>MaxFootIKStepCm)
            {
                MaxFootIKStepCm=FStep;
                WorstFootStepInfo=FString::Printf(TEXT("%s@%.3f f=%d (%.1f,%.1f,%.1f)->(%.1f,%.1f,%.1f)"),
                    *Ladder->TimelineName.ToString(),Ladder->SourceTime,Side,
                    PrevFootIKOffset[Side].X,PrevFootIKOffset[Side].Y,PrevFootIKOffset[Side].Z,
                    FootOff.X,FootOff.Y,FootOff.Z);
            }
        }
        PrevFootIKOffset[Side]=FootOff;
    }
    bHasPrev=true; PrevTimeline=Ladder->TimelineName;

    // 1. Authentic PBZ Slide-Down audit (steady-state Loop_Down_1 after the 0.25s BlendIn from Start_Top*):
    if(A->bSliding && Ladder->SourceTime>=0.25f)
    {
        ++SlideFrames;
        MaxSlideLeftX=FMath::Max(MaxSlideLeftX,float(WristLadder[0].X));
        const double TargetX=A->bYuYaoHands ? -11.5 : -12.5;
        const double TargetY=A->bYuYaoHands ? 40.5 : 40.0;
        WorstSlideRightXErr=FMath::Max(WorstSlideRightXErr,float(FMath::Abs(WristLadder[1].X-TargetX)));
        WorstSlideRightYErr=FMath::Max(WorstSlideRightYErr,float(FMath::Abs(WristLadder[1].Y-TargetY)));
        return;
    }

    // 2. Curve-driven climb-up rung-grab audit across Start_Bottom*, Loop_Up_1, and End_Up_1:
    for(int Side=0;Side<2;++Side)
    {
        const bool Support=A->bCurveHandIK && A->LastCurveWeight[Side]>=.98f && A->LastActiveRung[Side]>=0;
        if(!Support) continue;

        if(Ladder->Band==ELadderBand::BottomTransfer) ++StartHolds;
        else if(Ladder->Band==ELadderBand::TopTransfer) ++EndHolds;
        if(!A->bUpCycle) continue;

        ++Holds;
        MaxUpHoldZPullCm=FMath::Max(MaxUpHoldZPullCm,float(FMath::Abs(A->LastIKOffsetLadder[Side].Z)));
        const int32 Held=A->LastActiveRung[Side];
        const double SectionZ=double(A->RungBaseZ)-5.0+double(Held)*double(A->RungPitch);
        double HoldGap=999.0, MinDepth=999.0;
        for(const FVector& LocalPt : Points[Side])
        {
            FVector P=ToLadder.TransformPosition(LocalPt);
            if(FMath::Abs(P.Y)>32.0 || P.X>4.0 || P.X<-16.0) continue;
            P.Z-=SectionZ;
            if(P.Z<-4.0 || P.Z>14.0) continue;
            const double D=Surface[Held==A->LastRung?1:0].Distance(P);
            MinDepth=FMath::Min(MinDepth,D);
            HoldGap=FMath::Min(HoldGap,FMath::Abs(D));
        }
        if(HoldGap<900.0) WorstUpHoldGap=FMath::Max(WorstUpHoldGap,float(HoldGap));
        if(MinDepth<0.0) WorstUpDepth=FMath::Max(WorstUpDepth,float(-MinDepth));

        const auto Bone=[&](const TCHAR* L,const TCHAR* R){return LadderXf.InverseTransformPosition(Skin->GetSocketLocation(Side?R:L));};
        const FVector Mid01=Bone(TEXT("middle_01_l"),TEXT("middle_01_r"));
        const FVector Mid02=Bone(TEXT("middle_02_l"),TEXT("middle_02_r"));
        const FVector PalmCradle=FMath::Lerp(Mid01,Mid02,0.35);

        const double RungZ=double(A->RungBaseZ)+double(Held)*double(A->RungPitch);
        const double GoalX=A->bYuYaoHands ? -7.2 : -7.0;
        const double GoalZ=RungZ+(A->bYuYaoHands ? 2.0 : 2.3);
        const double PalmErr=FVector2D::Distance(FVector2D(PalmCradle.X,PalmCradle.Z),FVector2D(GoalX,GoalZ));
        WorstUpWristDist=FMath::Max(WorstUpWristDist,float(PalmErr));

        const FVector Elbow=Bone(TEXT("lowerarm_l"),TEXT("lowerarm_r"));
        const FVector Knuckle=Mid01;
        const FVector Forearm=(WristLadder[Side]-Elbow).GetSafeNormal();
        const FVector Palm=(Knuckle-WristLadder[Side]).GetSafeNormal();
        const float Bend=FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(Forearm.Dot(Palm),-1.,1.)));
        WorstPalmBend=FMath::Max(WorstPalmBend,Bend);

        const FName HandName=Side?TEXT("hand_r"):TEXT("hand_l");
        const FName FNameFore=Side?TEXT("lowerarm_r"):TEXT("lowerarm_l");
        const auto& Ref=Skin->GetSkeletalMeshAsset()->GetRefSkeleton();
        const auto& Neutral=Ref.GetRefBonePose()[Ref.FindBoneIndex(HandName)];
        const auto HandCS=Skin->GetSocketTransform(HandName,RTS_Component), ForeCS=Skin->GetSocketTransform(FNameFore,RTS_Component);
        const FQuat Delta=ForeCS.GetRotation().Inverse()*HandCS.GetRotation()*Neutral.GetRotation().Inverse();
        FQuat Swing,Roll; Delta.ToSwingTwist(Neutral.GetTranslation().GetSafeNormal(),Swing,Roll);
        WorstAxialTwist=FMath::Max(WorstAxialTwist,FMath::RadiansToDegrees(Roll.AngularDistance(FQuat::Identity)));
    }
}
#endif
