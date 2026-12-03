#include "SoulZiplineAnimation.h"
#include "Animation/AnimationPoseData.h"
#include "Animation/AnimInstanceProxy.h"
#include "Animation/AnimNodeBase.h"
#include "Animation/AnimSequence.h"
#include "AnimationRuntime.h"
#include "Components/SkeletalMeshComponent.h"
#include "TwoBoneIK.h"
#include "UObject/ConstructorHelpers.h"

namespace
{
struct FSoulAnimationProxy final : FAnimInstanceProxy
{
    using FAnimInstanceProxy::FAnimInstanceProxy;
    UAnimSequence* Current=nullptr;
    UAnimSequence* Outgoing=nullptr;
    UAnimSequence* ClosedHands=nullptr;
    float Time=0, OldTime=0, Age=1, Duration=.2f, Grip=0;
    FVector Goals[2]{}, Offsets[2]{};
    bool bManny=true;

    void PreUpdate(UAnimInstance* Instance,float Dt) override
    {
        FAnimInstanceProxy::PreUpdate(Instance,Dt);
        const auto* Anim=CastChecked<USoulZiplineAnimation>(Instance);
        auto* Next=Anim->bTraversing ? Anim->Sequence(Anim->RequestedClip) : nullptr;
        if (Next!=Current)
        {
            Outgoing=Current; OldTime=Time; Current=Next;
            Age=0; Duration=Next ? Anim->RequestedBlend : .24f;
        }
        Age+=Dt; Time=Anim->RequestedTime;
        if (Outgoing) OldTime=FMath::Min(OldTime+Dt,Outgoing->GetPlayLength());
        if (Age>=Duration) Outgoing=nullptr;
        Grip=Anim->GripWeight;
        bManny=!Anim->bYuYao;
        ClosedHands=Anim->Sequence(ESoulClip::Ride);
        const FTransform Mesh=Instance->GetSkelMeshComponent()->GetComponentTransform();
        for (int32 I=0;I<2;++I)
        {
            Goals[I]=Mesh.InverseTransformPosition(Anim->GripTargets[I]);
            Offsets[I]=Anim->PalmOffset(I!=0);
        }
    }

    void Sample(FPoseContext& Pose,UAnimSequence* Clip,float T,FAnimNode_Base* Root)
    {
        if (!Clip)
        {
            if (Root) EvaluateAnimationNode_WithRoot(Pose,Root);
            else Pose.ResetToRefPose();
            return;
        }
        FAnimationPoseData Data(Pose);
        Clip->GetAnimationPose(Data,FAnimExtractContext(double(T),true));
        Pose.Pose[FCompactPoseBoneIndex(0)].SetTranslation(FVector::ZeroVector);
    }

    void LockHands(FPoseContext& Out)
    {
        FPoseContext Closed(Out);
        Sample(Closed,ClosedHands,0,nullptr);
        FCSPose<FCompactPose> FK, Rest;
        FK.InitPose(Out.Pose); Rest.InitPose(Closed.Pose);
        const FBoneContainer& Bones=Out.Pose.GetBoneContainer();
        for (int32 I=0;I<2;++I)
        {
            const FName Name=I ? TEXT("hand_r") : TEXT("hand_l");
            const auto Hand=Bones.MakeCompactPoseIndex(FMeshPoseBoneIndex(Bones.GetPoseBoneIndexForBoneName(Name)));
            if (!Hand.IsValid()) continue;
            const auto Elbow=Bones.GetParentBoneIndex(Hand), Shoulder=Bones.GetParentBoneIndex(Elbow);
            const FTransform Parent=FK.GetComponentSpaceTransform(Bones.GetParentBoneIndex(Shoulder));
            FTransform A=FK.GetComponentSpaceTransform(Shoulder), B=FK.GetComponentSpaceTransform(Elbow), C=FK.GetComponentSpaceTransform(Hand);
            // Keep the authored elbow plane and hand orientation. Target the center of the curled fingers, not the wrist.
            const FQuat Rotation=FQuat::Slerp(C.GetRotation(),Rest.GetComponentSpaceTransform(Hand).GetRotation(),Grip);
            const FVector Wrist=Goals[I]-Rotation.RotateVector(Offsets[I]);
            const FVector Target=FMath::Lerp(C.GetLocation(),Wrist,Grip);
            const FVector ElbowPole=B.GetLocation()+FVector(I ? -6.f : 6.f,0.f,0.f)*Grip;
            AnimationCore::SolveTwoBoneIK(A,B,C,ElbowPole,Target,false,1,1);
            C.SetRotation(Rotation);
            Out.Pose[Shoulder]=A.GetRelativeTransform(Parent);
            Out.Pose[Elbow]=B.GetRelativeTransform(A);
            Out.Pose[Hand]=C.GetRelativeTransform(B);
            for (const auto Index:Out.Pose.ForEachBoneIndex())
            {
                auto P=Bones.GetParentBoneIndex(Index);
                while(P.IsValid() && P.GetInt()>Hand.GetInt()) P=Bones.GetParentBoneIndex(P);
                if (P==Hand) Out.Pose[Index].BlendWith(Closed.Pose[Index],Grip);
            }
        }
    }
    // Manny weights its arm shells to two auxiliary bones per segment. The source rig
    // has different roll axes. Preserve the solved joint positions, then distribute
    // axial rotation through Manny's own bind-space arm and twist chain.
    void DistributeMannyRoll(FPoseContext& Out,float Weight)
    {
        FPoseContext Reference(Out);
        Reference.ResetToRefPose();
        FCSPose<FCompactPose> Ref,FK;
        Ref.InitPose(Reference.Pose);
        FK.InitPose(Out.Pose);
        const FBoneContainer& Bones=Out.Pose.GetBoneContainer();
        const auto Index=[&](const FName Name)
        {
            return Bones.MakeCompactPoseIndex(FMeshPoseBoneIndex(Bones.GetPoseBoneIndexForBoneName(Name)));
        };
        for(int32 I=0;I<2;++I)
        {
            const auto Hand=Index(I ? TEXT("hand_r") : TEXT("hand_l"));
            if(!Hand.IsValid()) continue;
            const auto Fore=Bones.GetParentBoneIndex(Hand), Arm=Bones.GetParentBoneIndex(Fore), Clav=Bones.GetParentBoneIndex(Arm);
            const auto Parent=FK.GetComponentSpaceTransform(Clav);
            auto A=FK.GetComponentSpaceTransform(Arm),B=FK.GetComponentSpaceTransform(Fore);
            const auto C=FK.GetComponentSpaceTransform(Hand);
            const FVector UpperAxis=Reference.Pose[Fore].GetTranslation().GetSafeNormal();
            const FVector LowerAxis=Reference.Pose[Hand].GetTranslation().GetSafeNormal();
            const FQuat Delta=Reference.Pose[Arm].GetRotation().Inverse()*Out.Pose[Arm].GetRotation();
            FQuat Swing,Twist;
            Delta.ToSwingTwist(UpperAxis,Swing,Twist);
            const FQuat Unroll=FQuat::Slerp(FQuat::Identity,Twist.Inverse(),.62*Weight);
            A.SetRotation((A.GetRotation()*Unroll).GetNormalized());
            const FQuat WristDelta=B.GetRotation().Inverse()*C.GetRotation()*Reference.Pose[Hand].GetRotation().Inverse();
            WristDelta.ToSwingTwist(LowerAxis,Swing,Twist);
            const FQuat Pronation=FQuat::Slerp(FQuat::Identity,Twist,.30*Weight);
            B.SetRotation((B.GetRotation()*Pronation).GetNormalized());
            Out.Pose[Arm]=A.GetRelativeTransform(Parent);
            Out.Pose[Fore]=B.GetRelativeTransform(A);
            Out.Pose[Hand]=C.GetRelativeTransform(B);
            const auto Helpers=[&](FCompactPoseBoneIndex Segment,FCompactPoseBoneIndex End,
                                   FQuat Residual,FName First,FName Second)
            {
                const FTransform RefParent=Ref.GetComponentSpaceTransform(Segment);
                const FVector Length=Reference.Pose[End].GetTranslation();
                for(FName Name:{First,Second})
                {
                    const auto Id=Index(Name);
                    if(!Id.IsValid() || Bones.GetParentBoneIndex(Id)!=Segment) continue;
                    const FTransform Local=Ref.GetComponentSpaceTransform(Id).GetRelativeTransform(RefParent);
                    const double Fraction=FMath::Clamp(FVector::DotProduct(Local.GetLocation(),Length)/Length.SizeSquared(),0.,1.);
                    Out.Pose[Id].SetRotation((FQuat::Slerp(FQuat::Identity,Residual,Fraction)*Local.GetRotation()).GetNormalized());
                }
            };
            Helpers(Arm,Fore,Unroll.Inverse(),I ? TEXT("upperarm_twist_01_r") : TEXT("upperarm_twist_01_l"),
                    I ? TEXT("upperarm_twist_02_r") : TEXT("upperarm_twist_02_l"));
            Helpers(Fore,Hand,FQuat::Slerp(FQuat::Identity,Twist,.70*Weight),
                    I ? TEXT("lowerarm_twist_01_r") : TEXT("lowerarm_twist_01_l"),I ? TEXT("lowerarm_twist_02_r") : TEXT("lowerarm_twist_02_l"));
        }
    }


    bool Evaluate_WithRoot(FPoseContext& Out,FAnimNode_Base* Root) override
    {
        if(!Current && !Outgoing) return false; // normal third-person AnimGraph
        Sample(Out,Current,Time,Root);
        if (Age<Duration)
        {
            FPoseContext Old(Out);
            Sample(Old,Outgoing,OldTime,Root);
            FAnimationPoseData NewData(Out),OldData(Old);
            FAnimationRuntime::BlendTwoPosesTogetherInPlace(NewData,OldData,FMath::SmoothStep(0.f,Duration,Age));
        }
        if(Grip>UE_KINDA_SMALL_NUMBER && ClosedHands) LockHands(Out);
        if(bManny)
        {
            const float Alpha=FMath::SmoothStep(0.f,Duration,Age);
            DistributeMannyRoll(Out,Current ? (Outgoing ? 1.f : Alpha) : 1.f-Alpha);
        }
        return true;
    }
};
}
USoulZiplineAnimation::USoulZiplineAnimation()
{
    for(const TCHAR* N:{TEXT("Hun_GASP_Run_Reface_Start_F_L_090_SpecialMoveTest"),TEXT("Hun_GASP_Run_Reface_Start_F_R_090_SpecialMoveTest"),
        TEXT("Hun_RopeSliding_Start"),TEXT("Hun_RopeSliding_Loop"),TEXT("Hun_RopeSliding_End")})
    {
        ConstructorHelpers::FObjectFinder<UAnimSequence> S(*FString::Printf(TEXT("/Game/SoulZipline/Animations/%s"),N));
        ConstructorHelpers::FObjectFinder<UAnimSequence> M(*FString::Printf(TEXT("/Game/SoulZipline/Animations/Manny/Manny_%s"),N));
        ConstructorHelpers::FObjectFinder<UAnimSequence> Y(*FString::Printf(TEXT("/Game/SoulZipline/Animations/YuYao/YuYao_%s"),N));
        SourceClips.Add(S.Object); MannyClips.Add(M.Object); YuYaoClips.Add(Y.Object);
    }
}
UAnimSequence* USoulZiplineAnimation::Sequence(ESoulClip Clip) const
{
    const int32 I=int32(Clip)-1;
    const auto& Clips=bYuYao ? YuYaoClips : MannyClips;
    return Clips.IsValidIndex(I) ? Clips[I].Get() : nullptr;
}
void USoulZiplineAnimation::Show(ESoulClip Clip,float T,float Blend)
{
    bTraversing=true; RequestedClip=Clip; RequestedTime=T; RequestedBlend=Blend;
}
void USoulZiplineAnimation::ResumeLocomotion(){ bTraversing=false; GripWeight=0; }
FVector USoulZiplineAnimation::RootTravel(ESoulClip Clip,float T) const
{
    const auto* Seq=SourceClips[int32(Clip)-1].Get();
    return FRotator(0,-90,0).RotateVector(Seq->ExtractRootTrackTransform(FAnimExtractContext(double(T)),nullptr).GetTranslation()
        -Seq->ExtractRootTrackTransform(FAnimExtractContext(0.),nullptr).GetTranslation());
}
FVector USoulZiplineAnimation::GripCenterLocal() const
{
    return bYuYao ? FVector(2.15,35.15,219.86) : FVector(2.88,32.76,206.61);
}
FVector USoulZiplineAnimation::PalmOffset(bool Right) const
{
    if(bYuYao) return Right ? FVector(-7.281,1.911,1.093) : FVector(7.622,-2.436,-.882);
    return Right ? FVector(-7.570,.603,1.709) : FVector(7.970,-1.179,-1.734);
}
FAnimInstanceProxy* USoulZiplineAnimation::CreateAnimInstanceProxy(){return new FSoulAnimationProxy(this);}
void USoulZiplineAnimation::DestroyAnimInstanceProxy(FAnimInstanceProxy* P){delete static_cast<FSoulAnimationProxy*>(P);}


