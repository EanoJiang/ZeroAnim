#include "SoulLadderAnimation.h"
#include "Animation/AnimInstanceProxy.h"
#include "Animation/AnimationPoseData.h"
#include "Animation/AnimSequence.h"
#include "AnimationRuntime.h"
#include "Components/SkeletalMeshComponent.h"
#include "TwoBoneIK.h"

namespace
{
static const FName NAME_IK_Hand_L(TEXT("IK_Hand_L"));
static const FName NAME_IK_Hand_R(TEXT("IK_Hand_R"));

static const FName NAME_IK_SideRail_R(TEXT("IK_SideRail_R"));

static float Quintic(float U)
{
    U = FMath::Clamp(U, 0.f, 1.f);
    return U * U * U * (U * (U * 6.f - 15.f) + 10.f);
}

struct FLadderProxy final : FAnimInstanceProxy
{
    using FAnimInstanceProxy::FAnimInstanceProxy;
    int32 LastRung=0;
    float Pitch=50.f, RungBaseZ=30.f, SideRailWeight=0.f;
    int32 HintRung[2]{-1,-1};
    float HandIKScale[2]{1.f,1.f};
    int32 LatchedRung[2]{-1,-1};
    bool bCurveHandIK=false, bTopVaultGrab=false, bCurveSideRailRight=false, bUpCycle=false, bSideRailRight=false;
    FLadderContactStyle ContactStyle;
    double CapsuleZ=0;
    UAnimSequence* Primary = nullptr;
    UAnimSequence* Secondary = nullptr;
    float Time = 0, OtherTime = 0, Blend = 0, Weight = 0, LastDt = 1.f/60.f;
    FVector Offsets[4]{};
    FTransform MeshToLadder;
    bool bSliding=false, bReturnToGraph=false;
    float Weights[4]{};

    // Persistent C2 offset-decay state for hands & feet so turning IK ON/OFF never snaps or tugs arms backward.
    FVector PrevHandOffset[2]{FVector::ZeroVector,FVector::ZeroVector};
    FVector HandReleaseStart[2]{FVector::ZeroVector,FVector::ZeroVector};
    float PrevHandEffectiveW[2]{0.f,0.f};
    float HandReleaseAge[2]{1.f,1.f};
    float HandReleaseDuration[2]{0.15f,0.15f};
    bool bHandReachedHold[2]{false,false};
    bool bHandReleasing[2]{false,false};

    FVector PrevFootOffset[2]{FVector::ZeroVector,FVector::ZeroVector};

    // Output diagnostics copied to USoulLadderAnimation each frame.
    FVector OutIKOffset[2]{FVector::ZeroVector,FVector::ZeroVector};
    float OutAttach[2]{0.f,0.f};
    float OutCurve[2]{0.f,0.f};
    int32 OutActiveRung[2]{-1,-1};
    FVector OutFootIKOffset[2]{FVector::ZeroVector,FVector::ZeroVector};

    TArray<FTransform> GroundLocalPose;
    uint32 GroundPoseRevision = 0;

    void ResetSmoothState()
    {
        for(int I=0;I<2;++I)
        {
            LatchedRung[I]=-1;
            PrevHandOffset[I]=HandReleaseStart[I]=FVector::ZeroVector;
            PrevHandEffectiveW[I]=0.f; HandReleaseAge[I]=1.f;
            bHandReachedHold[I]=bHandReleasing[I]=false;
            PrevFootOffset[I]=FVector::ZeroVector;
        }
    }

    void PreUpdate(UAnimInstance* Instance, float Dt) override
    {
        FAnimInstanceProxy::PreUpdate(Instance, Dt);
        LastDt = FMath::Clamp(Dt, 1.f/240.f, 0.1f);
        auto* A = CastChecked<USoulLadderAnimation>(Instance);
        if(GroundPoseRevision!=A->GroundPoseRevision)
        {
            GroundLocalPose=A->GroundLocalPose; GroundPoseRevision=A->GroundPoseRevision;
            ResetSmoothState();
        }
        bReturnToGraph=A->ReturnDuration>0 && A->Primary;
        if(bReturnToGraph)
        {
            A->ReturnAge+=Dt;
            A->PrimaryTime=FMath::Min(A->PrimaryTime+Dt*A->ReturnRate,A->Primary->GetPlayLength());
            const float Fraction=FMath::Clamp(A->ReturnAge/A->ReturnDuration,0.f,1.f);
            A->PoseWeight=1-FAlphaBlend::AlphaToBlendOption(Fraction,A->ReturnShape,nullptr);
            if(Fraction>=1){A->ReturnDuration=0;A->Primary=nullptr;}
        }
        Primary = A->Primary; Secondary = A->Secondary;
        Time = A->PrimaryTime; OtherTime = A->SecondaryTime;
        Blend = A->SecondaryWeight; Weight = A->PoseWeight;
        MeshToLadder=Instance->GetSkelMeshComponent()->GetComponentTransform().GetRelativeTransform(A->LadderFrame);
        bSliding=A->bSliding; bUpCycle=A->bUpCycle; bCurveHandIK=A->bCurveHandIK; bTopVaultGrab=A->bTopVaultGrab;
        ContactStyle=A->ContactStyle; bCurveSideRailRight=A->bCurveSideRailRight; bSideRailRight=A->bSideRailRight; SideRailWeight=A->SideRailWeight;
        CapsuleZ=A->CapsuleZ; Pitch=A->RungPitch; RungBaseZ=A->RungBaseZ; LastRung=A->LastRung;
        if(!Primary || bReturnToGraph)
        {
            ResetSmoothState();
        }
        for(int I=0;I<2;++I)
        {
            HintRung[I]=A->HintRung[I];
            HandIKScale[I]=A->HandIKScale[I];
        }
        for(int32 I=0;I<4;++I){Offsets[I]=A->ContactOffset[I]; Weights[I]=A->ContactWeight[I];}
    }

    // Copy freshly evaluated IK diagnostics back on the Game Thread right after evaluation
    // so telemetry matches the exact same frame's skeletal mesh transforms (zero 1-frame lag).
    void PostUpdate(UAnimInstance* Instance) const override
    {
        FAnimInstanceProxy::PostUpdate(Instance);
        auto* A = CastChecked<USoulLadderAnimation>(Instance);
        for(int I=0;I<2;++I)
        {
            A->LastIKOffsetLadder[I]=OutIKOffset[I];
            A->LastAttachWeight[I]=OutAttach[I];
            A->LastCurveWeight[I]=OutCurve[I];
            A->LastActiveRung[I]=OutActiveRung[I];
            A->LastFootIKOffsetLadder[I]=OutFootIKOffset[I];
        }
    }

    static void Sample(FPoseContext& Pose, UAnimSequence* Clip, float T)
    {
        FAnimationPoseData Data(Pose);
        Clip->GetAnimationPose(Data,FAnimExtractContext(double(T),true));
        const FCompactPoseBoneIndex RootBone(0);
        Pose.Pose[RootBone]=Pose.Pose.GetBoneContainer().GetRefPoseTransform(RootBone);
    }

    // Apply two-bone arm IK + smooth clavicle assist + wrist twist relaxation to reach DesiredLadder.
    FVector ApplyArmIK(FPoseContext& Out, FCSPose<FCompactPose>& FK, FCompactPoseBoneIndex Hand, const FVector& DesiredLadder, float BlendW, bool bClampWristTwist)
    {
        const auto& Bones = Out.Pose.GetBoneContainer();
        const auto Elbow = Bones.GetParentBoneIndex(Hand);
        const auto Arm = Bones.GetParentBoneIndex(Elbow);
        const auto Clav = Bones.GetParentBoneIndex(Arm);
        const FTransform Original = FK.GetComponentSpaceTransform(Hand);
        const FVector Raw = MeshToLadder.TransformPosition(Original.GetLocation());
        if(!Elbow.IsValid() || !Arm.IsValid() || !Clav.IsValid()) return FVector::ZeroVector;

        FTransform OrigClav = FK.GetComponentSpaceTransform(Clav);
        FTransform OrigArm = FK.GetComponentSpaceTransform(Arm);
        FTransform OrigElbow = FK.GetComponentSpaceTransform(Elbow);
        const FQuat OrigForearmRot = OrigElbow.GetRotation();
        const double ArmLength = FVector::Dist(OrigArm.GetLocation(), OrigElbow.GetLocation()) + FVector::Dist(OrigElbow.GetLocation(), Original.GetLocation());
        const double ClavLength = FVector::Dist(OrigClav.GetLocation(), OrigArm.GetLocation());
        const FVector ShoulderLadder = MeshToLadder.TransformPosition(OrigArm.GetLocation());
        const FVector ClavLadder = MeshToLadder.TransformPosition(OrigClav.GetLocation());

        FVector Desired = DesiredLadder;
        if(FVector::Dist(ShoulderLadder, Desired) > ArmLength - 0.5)
        {
            const double MaxReach = ArmLength + ClavLength * 0.90 - 0.5;
            Desired = ClavLadder + (Desired - ClavLadder).GetClampedToMaxSize(MaxReach);
        }
        const FVector Goal = MeshToLadder.InverseTransformPosition(Desired);

        FTransform Parent = OrigClav, A = OrigArm, B = OrigElbow, C = Original;
        if(FVector::Dist(A.GetLocation(), Goal) > ArmLength - 0.25)
        {
            const FVector Link = A.GetLocation() - Parent.GetLocation();
            const FVector Ray = Goal - Parent.GetLocation();
            const double L = Link.Size(), D = Ray.Size();
            if(L > 1.0 && D > 1.0)
            {
                const FVector Dir = Ray / D;
                const double Cos = FMath::Clamp((D*D + L*L - FMath::Square(ArmLength - 0.25)) / (2.0 * D * L), -1.0, 1.0);
                const FVector Normal = (Link - Dir * Link.Dot(Dir)).GetSafeNormal();
                if(!Normal.IsNearlyZero())
                {
                    const FVector NewLink = L * (Dir * Cos + Normal * FMath::Sqrt(FMath::Max(0.0, 1.0 - Cos*Cos)));
                    const FQuat Swing = FQuat::FindBetweenNormals(Link / L, NewLink.GetSafeNormal());
                    Parent.SetRotation((Swing * Parent.GetRotation()).GetNormalized());
                    const auto ClavParent = Bones.GetParentBoneIndex(Clav);
                    if(ClavParent.IsValid())
                        Out.Pose[Clav] = Parent.GetRelativeTransform(FK.GetComponentSpaceTransform(ClavParent));
                    const FVector Shift = NewLink - Link;
                    A.AddToTranslation(Shift); B.AddToTranslation(Shift); C.AddToTranslation(Shift);
                }
            }
        }

        const FVector Pole = B.GetLocation();
        AnimationCore::SolveTwoBoneIK(A, B, C, Pole, Goal, false, 1.0, 1.0);

        const FQuat ForearmDelta = (B.GetRotation() * OrigForearmRot.Inverse()).GetNormalized();
        FQuat HandCSRot = bClampWristTwist
            ? (ForearmDelta * Original.GetRotation()).GetNormalized()
            : (FQuat::Slerp(FQuat::Identity, ForearmDelta, 0.70f * BlendW) * Original.GetRotation()).GetNormalized();

        if(bClampWristTwist)
        {
            const FTransform& HandRef = Bones.GetRefPoseTransform(Hand);
            const FVector TwistAxis = HandRef.GetTranslation().GetSafeNormal();
            if(!TwistAxis.IsNearlyZero())
            {
                const FQuat HandLocal = B.GetRotation().Inverse() * HandCSRot;
                const FQuat Rel = HandLocal * HandRef.GetRotation().Inverse();
                FQuat SwingQ, TwistQ;
                Rel.ToSwingTwist(TwistAxis, SwingQ, TwistQ);
                const double TwistAngle = TwistQ.AngularDistance(FQuat::Identity);
                const double MaxTwistRad = FMath::DegreesToRadians(46.0);
                if(TwistAngle > MaxTwistRad)
                {
                    const FQuat ClampedTwist = FQuat::Slerp(FQuat::Identity, TwistQ, float(MaxTwistRad / TwistAngle));
                    const FQuat RelaxedLocal = (SwingQ * ClampedTwist * HandRef.GetRotation()).GetNormalized();
                    HandCSRot = (B.GetRotation() * RelaxedLocal).GetNormalized();
                }
            }
        }
        C.SetRotation(HandCSRot);

        Out.Pose[Arm] = A.GetRelativeTransform(Parent);
        Out.Pose[Elbow] = B.GetRelativeTransform(A);
        Out.Pose[Hand] = C.GetRelativeTransform(B);
        return MeshToLadder.TransformPosition(C.GetLocation()) - Raw;
    }

    // Curve-driven, drag-free hand contact IK with AAA Offset-Decay Release:
    // - While approaching/holding a rung, palm cradle wraps cleanly over the wooden bar center with C2 quintic blending.
    // - The instant the authored curve drops off its hold plateau (or ladder state releases), we DO NOT keep dragging
    //   the hand back toward the old rung while the torso leaps upward; instead we latch the final small IK offset and
    //   decay that offset smoothly to zero over ~0.14 s via C2 quintic easing. Zero rubber-band tug, zero twitch/pop.
    void SolveHand(FPoseContext& Out, FCSPose<FCompactPose>& FK, int Side, FCompactPoseBoneIndex Hand, float CurveWeight, float EffectiveSideRailW)
    {
        OutIKOffset[Side] = FVector::ZeroVector;
        OutAttach[Side] = 0.f;
        OutCurve[Side] = CurveWeight;
        OutActiveRung[Side] = -1;

        const FTransform Original = FK.GetComponentSpaceTransform(Hand);
        const FVector Raw = MeshToLadder.TransformPosition(Original.GetLocation());
        const float EffectiveCurve = bCurveHandIK ? FMath::Clamp(CurveWeight * HandIKScale[Side], 0.f, 1.f) : 0.f;
        const bool bWantRightRail = (Side == 1 && EffectiveSideRailW > 0.001f);

        // Trigger smooth Offset-Decay Release whenever a held hand begins releasing off a rung (or exits climb/hold).
        if(!bWantRightRail)
        {
            const bool bCurveFallingFromHold = bHandReachedHold[Side] && (EffectiveCurve < PrevHandEffectiveW[Side] - 0.02f || EffectiveCurve < 0.72f);
            const bool bStateDroppedWhileActive = (!bCurveHandIK || EffectiveCurve <= 0.001f)
                && !bHandReleasing[Side] && (PrevHandOffset[Side].SizeSquared() > 0.04);
            if(bCurveFallingFromHold || bStateDroppedWhileActive)
            {
                bHandReachedHold[Side] = false;
                bHandReleasing[Side] = true;
                HandReleaseStart[Side] = PrevHandOffset[Side];
                HandReleaseAge[Side] = 0.f;
                HandReleaseDuration[Side] = 0.15f;
                LatchedRung[Side] = -1;
            }
            // Cancel an ongoing decay cleanly if a brand-new grab curve starts rising again.
            if(bHandReleasing[Side] && EffectiveCurve > 0.04f && EffectiveCurve > PrevHandEffectiveW[Side] + 0.015f)
            {
                bHandReleasing[Side] = false;
            }
        }
        else
        {
            bHandReleasing[Side] = false;
            bHandReachedHold[Side] = false;
        }

        // Case 1: Offset-Decay Release (hand moves 100% freely with animation while last tiny offset melts to 0).
        if(bHandReleasing[Side] && !bWantRightRail)
        {
            HandReleaseAge[Side] += LastDt;
            const float Alpha = 1.f - Quintic(HandReleaseAge[Side] / FMath::Max(0.02f, HandReleaseDuration[Side]));
            PrevHandEffectiveW[Side] = EffectiveCurve;
            if(Alpha <= 0.002f || HandReleaseStart[Side].SizeSquared() <= 0.01)
            {
                bHandReleasing[Side] = false;
                PrevHandOffset[Side] = FVector::ZeroVector;
                return;
            }
            const FVector DecayedOffset = HandReleaseStart[Side] * double(Alpha);
            const FVector SolvedOff = ApplyArmIK(Out, FK, Hand, Raw + DecayedOffset, Alpha, true);
            PrevHandOffset[Side] = SolvedOff;
            OutIKOffset[Side] = SolvedOff;
            OutAttach[Side] = Alpha;
            return;
        }

        // Case 2: Pure right vertical side-rail slide (no rung blend active).
        const bool bPureSideRail = bWantRightRail && (EffectiveCurve <= 0.001f);
        if(bPureSideRail)
        {
            LatchedRung[Side] = -1;
            const float Attach = Quintic(EffectiveSideRailW);
            PrevHandEffectiveW[Side] = 0.f;
            if(Attach <= KINDA_SMALL_NUMBER)
            {
                PrevHandOffset[Side] = FVector::ZeroVector;
                return;
            }
            const double RailX = ContactStyle.RailX;
            const double RailY = ContactStyle.RailY;
            const FVector RawRail(RailX, RailY, Raw.Z);
            const FVector TargetOff = (RawRail - Raw).GetClampedToMaxSize(18.0) * double(Attach);
            const FVector SlewOff = (Attach < 0.98f)
                ? (PrevHandOffset[Side] + (TargetOff - PrevHandOffset[Side]).GetClampedToMaxSize(340.0 * double(LastDt)))
                : TargetOff;
            const FVector SolvedOff = ApplyArmIK(Out, FK, Hand, Raw + SlewOff, Attach, false);
            PrevHandOffset[Side] = SolvedOff;
            OutIKOffset[Side] = SolvedOff;
            OutAttach[Side] = Attach;
            return;
        }

        // Case 3: Active Rung Contact (and optional coordinated handoff with right vertical side rail during reverse/brake).
        if(bCurveHandIK && (EffectiveCurve > 0.001f || bWantRightRail))
        {
            // Use the authored C1 Cubic Auto AnimSequence curve directly (avoiding double-S-curve steep mid-slope).
            const float RailW = bWantRightRail ? Quintic(EffectiveSideRailW) : 0.f;
            const float CurveW = EffectiveCurve;
            const float Attach = bWantRightRail ? FMath::Clamp(FMath::Max(CurveW, RailW), 0.f, 1.f) : CurveW;
            PrevHandEffectiveW[Side] = EffectiveCurve;
            if(EffectiveCurve >= 0.72f && !bWantRightRail) bHandReachedHold[Side] = true;
            if(Attach <= 0.001f)
            {
                LatchedRung[Side] = -1;
                PrevHandOffset[Side] = FVector::ZeroVector;
                return;
            }

            const auto& BonesRef = Out.Pose.GetBoneContainer();
            const FName Mid01Name = Side ? TEXT("middle_01_r") : TEXT("middle_01_l");
            const FName Mid02Name = Side ? TEXT("middle_02_r") : TEXT("middle_02_l");
            const auto Mid01 = BonesRef.MakeCompactPoseIndex(FMeshPoseBoneIndex(BonesRef.GetPoseBoneIndexForBoneName(Mid01Name)));
            const auto Mid02 = BonesRef.MakeCompactPoseIndex(FMeshPoseBoneIndex(BonesRef.GetPoseBoneIndexForBoneName(Mid02Name)));

            FVector PalmCS = Original.GetLocation();
            if(Mid01.IsValid() && Mid02.IsValid())
                PalmCS = FMath::Lerp(FK.GetComponentSpaceTransform(Mid01).GetLocation(), FK.GetComponentSpaceTransform(Mid02).GetLocation(), 0.35);
            else if(Mid01.IsValid())
                PalmCS = FK.GetComponentSpaceTransform(Mid01).GetLocation();

            const FVector PalmOffsetCS = PalmCS - Original.GetLocation();
            const FVector PalmOffsetLadder = MeshToLadder.TransformPosition(PalmCS) - Raw;
            const FVector RawPalm = Raw + PalmOffsetLadder;

            if(LatchedRung[Side] < 0)
            {
                if(HintRung[Side] >= 0)
                {
                    LatchedRung[Side] = FMath::Clamp(HintRung[Side], 0, LastRung);
                }
                else
                {
                    const double TargetOffZ = bTopVaultGrab ? 2.8 : ContactStyle.PalmTargetZOff;
                    LatchedRung[Side] = FMath::Clamp(FMath::RoundToInt((RawPalm.Z - TargetOffZ - RungBaseZ) / Pitch), 0, LastRung);
                }
            }
            const int32 N = LatchedRung[Side];
            OutActiveRung[Side] = N;
            const double RungZ = double(RungBaseZ) + double(N) * double(Pitch);

            // Wrap the palm cradle over the top-front crown of the wooden rung bar (X in [-10.3, -2.5], center ~ -6.4)
            // instead of jamming knuckles to -8.8 (which previously forced -10.3 cm backward arm shove on every grip).
            const bool TopVault = (bTopVaultGrab && N == LastRung);
            const double PalmX = TopVault
                ? FMath::Clamp(RawPalm.X, -11.5, -6.5)
                : ContactStyle.PalmX;
            const double PalmY = Side ? FMath::Clamp(RawPalm.Y, 17.5, 25.5) : FMath::Clamp(RawPalm.Y, -25.5, -17.5);
            const double PalmZ = RungZ + (TopVault ? 2.8 : ContactStyle.PalmTargetZOff);
            const FVector PalmTargetLadder(PalmX, PalmY, PalmZ);

            FVector RailTargetLadder = Raw;
            const float RailFrac = bWantRightRail ? (RailW / FMath::Max(0.001f, CurveW + RailW)) : 0.f;
            if(bWantRightRail)
            {
                const double RailX = ContactStyle.RailX;
                const double RailY = ContactStyle.RailY;
                const FVector RawRail(RailX, RailY, Raw.Z);
                RailTargetLadder = Raw + (RawRail - Raw).GetClampedToMaxSize(18.0);
            }

            auto ComputeWristTarget = [&](const FVector& OffsetLadder) -> FVector
            {
                const FVector Unclamped = PalmTargetLadder - OffsetLadder;
                FVector Delta = (Unclamped - Raw).GetClampedToMaxSize(32.0);
                Delta.X = FMath::Max(Delta.X, -13.0);
                const FVector RungWrist = Raw + Delta;
                return bWantRightRail ? FMath::Lerp(RungWrist, RailTargetLadder, RailFrac) : RungWrist;
            };
            FVector TargetLadder = ComputeWristTarget(PalmOffsetLadder);

            const auto& Bones = Out.Pose.GetBoneContainer();
            const auto Elbow = Bones.GetParentBoneIndex(Hand);
            const auto Arm = Bones.GetParentBoneIndex(Elbow);
            const auto Clav = Bones.GetParentBoneIndex(Arm);
            if(!Elbow.IsValid() || !Arm.IsValid() || !Clav.IsValid()) return;

            const FTransform OrigArm = FK.GetComponentSpaceTransform(Arm);
            const FTransform OrigElbow = FK.GetComponentSpaceTransform(Elbow);
            const FTransform OrigClav = FK.GetComponentSpaceTransform(Clav);
            const FQuat OrigForearmRot = OrigElbow.GetRotation();
            const double ArmLength = FVector::Dist(OrigArm.GetLocation(), OrigElbow.GetLocation()) + FVector::Dist(OrigElbow.GetLocation(), Original.GetLocation());
            const double ClavLength = FVector::Dist(OrigClav.GetLocation(), OrigArm.GetLocation());
            const FVector ShoulderLadder = MeshToLadder.TransformPosition(OrigArm.GetLocation());
            const FVector ClavLadder = MeshToLadder.TransformPosition(OrigClav.GetLocation());

            auto SolveArmPass = [&](const FVector& WristTargetLadder, FTransform& OutClav, FTransform& OutArm, FTransform& OutElbow, FTransform& OutHand, bool bWriteClav)
            {
                OutClav = OrigClav; OutArm = OrigArm; OutElbow = OrigElbow; OutHand = Original;
                const FVector RawTargetOff = (WristTargetLadder - Raw) * double(Attach);
                // Continuous slew-rate ceiling (zero threshold cliff) so hand IK never teleports at any frame rate,
                // while tracking full rung holds tightly (560 cm/s on plateau, 460 cm/s during approach/handoff).
                const double MaxHandRate = (Attach >= 0.96f && !bWantRightRail) ? 560.0 : 460.0;
                const FVector FinalOff = PrevHandOffset[Side] + (RawTargetOff - PrevHandOffset[Side]).GetClampedToMaxSize(MaxHandRate * double(LastDt));
                FVector Desired = Raw + FinalOff;
                if(FVector::Dist(ShoulderLadder, Desired) > ArmLength - 0.5)
                {
                    const double MaxReach = ArmLength + ClavLength * 0.90 - 0.5;
                    Desired = ClavLadder + (Desired - ClavLadder).GetClampedToMaxSize(MaxReach);
                }
                const FVector Goal = MeshToLadder.InverseTransformPosition(Desired);
                if(FVector::Dist(OutArm.GetLocation(), Goal) > ArmLength - 0.25)
                {
                    const FVector Link = OutArm.GetLocation() - OutClav.GetLocation();
                    const FVector Ray = Goal - OutClav.GetLocation();
                    const double L = Link.Size(), D = Ray.Size();
                    if(L > 1.0 && D > 1.0)
                    {
                        const FVector Dir = Ray / D;
                        const double Cos = FMath::Clamp((D*D + L*L - FMath::Square(ArmLength - 0.25)) / (2.0 * D * L), -1.0, 1.0);
                        const FVector Normal = (Link - Dir * Link.Dot(Dir)).GetSafeNormal();
                        if(!Normal.IsNearlyZero())
                        {
                            const FVector NewLink = L * (Dir * Cos + Normal * FMath::Sqrt(FMath::Max(0.0, 1.0 - Cos*Cos)));
                            const FQuat Swing = FQuat::FindBetweenNormals(Link / L, NewLink.GetSafeNormal());
                            OutClav.SetRotation((Swing * OutClav.GetRotation()).GetNormalized());
                            if(bWriteClav)
                            {
                                const auto ClavParent = Bones.GetParentBoneIndex(Clav);
                                if(ClavParent.IsValid())
                                    Out.Pose[Clav] = OutClav.GetRelativeTransform(FK.GetComponentSpaceTransform(ClavParent));
                            }
                            const FVector Shift = NewLink - Link;
                            OutArm.AddToTranslation(Shift); OutElbow.AddToTranslation(Shift); OutHand.AddToTranslation(Shift);
                        }
                    }
                }
                const FVector Pole = OutElbow.GetLocation();
                AnimationCore::SolveTwoBoneIK(OutArm, OutElbow, OutHand, Pole, Goal, false, 1.0, 1.0);
                const FQuat ForearmDelta = (OutElbow.GetRotation() * OrigForearmRot.Inverse()).GetNormalized();
                FQuat HandCSRot = (ForearmDelta * Original.GetRotation()).GetNormalized();
                const FTransform& HandRef = Bones.GetRefPoseTransform(Hand);
                const FVector TwistAxis = HandRef.GetTranslation().GetSafeNormal();
                if(!TwistAxis.IsNearlyZero())
                {
                    const FQuat HandLocal = OutElbow.GetRotation().Inverse() * HandCSRot;
                    const FQuat Rel = HandLocal * HandRef.GetRotation().Inverse();
                    FQuat SwingQ, TwistQ;
                    Rel.ToSwingTwist(TwistAxis, SwingQ, TwistQ);
                    const double TwistAngle = TwistQ.AngularDistance(FQuat::Identity);
                    const double MaxTwistRad = FMath::DegreesToRadians(46.0);
                    if(TwistAngle > MaxTwistRad)
                    {
                        const FQuat ClampedTwist = FQuat::Slerp(FQuat::Identity, TwistQ, float(MaxTwistRad / TwistAngle));
                        const FQuat RelaxedLocal = (SwingQ * ClampedTwist * HandRef.GetRotation()).GetNormalized();
                        HandCSRot = (OutElbow.GetRotation() * RelaxedLocal).GetNormalized();
                    }
                }
                OutHand.SetRotation(HandCSRot);
            };

            FTransform Parent, A, B, C;
            const int32 Passes = (Attach > 0.05f && !PalmOffsetCS.IsNearlyZero()) ? 3 : 1;
            for(int32 Pass = 0; Pass < Passes; ++Pass)
            {
                const bool bFinalPass = (Pass == Passes - 1);
                SolveArmPass(TargetLadder, Parent, A, B, C, bFinalPass);
                if(!bFinalPass)
                {
                    const FQuat HandDelta = (C.GetRotation() * Original.GetRotation().Inverse()).GetNormalized();
                    const FVector RotatedOffsetLadder = MeshToLadder.TransformVector(HandDelta.RotateVector(PalmOffsetCS));
                    TargetLadder = ComputeWristTarget(RotatedOffsetLadder);
                }
            }

            Out.Pose[Arm] = A.GetRelativeTransform(Parent);
            Out.Pose[Elbow] = B.GetRelativeTransform(A);
            Out.Pose[Hand] = C.GetRelativeTransform(B);

            const FVector SolvedOff = MeshToLadder.TransformPosition(C.GetLocation()) - Raw;
            PrevHandOffset[Side] = SolvedOff;
            OutIKOffset[Side] = SolvedOff;
            OutAttach[Side] = Attach;
            return;
        }

        LatchedRung[Side] = -1;
        PrevHandEffectiveW[Side] = 0.f;
        PrevHandOffset[Side] = FVector::ZeroVector;
    }

    // Smooth slew-limited background light foot touch for slide-rail and climb-up cycles (zero IK snap).
    void SolveFoot(FPoseContext& Out, FCSPose<FCompactPose>& FK, int FootSide, FCompactPoseBoneIndex End)
    {
        OutFootIKOffset[FootSide] = FVector::ZeroVector;

        const auto& Bones = Out.Pose.GetBoneContainer();
        const auto Mid = Bones.GetParentBoneIndex(End);
        const auto Start = Bones.GetParentBoneIndex(Mid);
        if(!Mid.IsValid() || !Start.IsValid()) return;

        auto A = FK.GetComponentSpaceTransform(Start);
        auto B = FK.GetComponentSpaceTransform(Mid);
        auto C = FK.GetComponentSpaceTransform(End);
        const FQuat Rotation = C.GetRotation();
        const FVector FootOff = Offsets[2 + FootSide];
        const FVector Contact = MeshToLadder.TransformPosition(C.TransformPosition(FootOff));

        FVector DesiredOff = FVector::ZeroVector;
        const float BaseW = Weights[2 + FootSide];
        if(BaseW > KINDA_SMALL_NUMBER)
        {
            FVector OnWood = Contact;
            double W = 0.0;
            if(bSliding)
            {
                const bool Right = (FootSide == 1);
                OnWood.X = -8.5;
                OnWood.Y = Right ? 41.0 : -39.0;
                const double Error = FVector::Dist(Contact, OnWood);
                W = BaseW * (1.0 - FMath::SmoothStep(6.0, 22.0, Error));
            }
            else if(bUpCycle && Contact.X >= -18.0 && FMath::Abs(Contact.Y) <= 32.0)
            {
                const double RungTopOffset = double(RungBaseZ) + ContactStyle.FootRungTopOffset;
                const int32 N = FMath::Clamp(FMath::RoundToInt((Contact.Z - RungTopOffset) / Pitch), 0, LastRung);
                OnWood.X = -9.2;
                OnWood.Z = RungTopOffset + double(N) * double(Pitch);
                const double Error = FVector::Dist(Contact, OnWood);
                W = BaseW * (1.0 - FMath::SmoothStep(5.0, 18.0, Error));
            }
            if(W > KINDA_SMALL_NUMBER)
            {
                DesiredOff = (OnWood - Contact).GetClampedToMaxSize(14.0) * W;
            }
        }

        const FVector FinalOff = PrevFootOffset[FootSide] + (DesiredOff - PrevFootOffset[FootSide]).GetClampedToMaxSize(420.0 * double(LastDt));
        if(FinalOff.SizeSquared() <= 0.0004)
        {
            PrevFootOffset[FootSide] = FVector::ZeroVector;
            return;
        }

        const FVector Goal = MeshToLadder.InverseTransformPosition(Contact + FinalOff) - Rotation.RotateVector(FootOff);
        const FVector Pole = B.GetLocation();
        AnimationCore::SolveTwoBoneIK(A, B, C, Pole, Goal, false, 1.0, 1.0);
        C.SetRotation(Rotation);
        const auto StartParent = Bones.GetParentBoneIndex(Start);
        if(StartParent.IsValid())
            Out.Pose[Start] = A.GetRelativeTransform(FK.GetComponentSpaceTransform(StartParent));
        Out.Pose[Mid] = B.GetRelativeTransform(A);
        Out.Pose[End] = C.GetRelativeTransform(B);

        const FVector SolvedOff = MeshToLadder.TransformPosition(C.TransformPosition(FootOff)) - Contact;
        PrevFootOffset[FootSide] = SolvedOff;
        OutFootIKOffset[FootSide] = SolvedOff;
    }

    bool Evaluate_WithRoot(FPoseContext& Out, FAnimNode_Base* Root) override
    {
        if (!Primary) return false;
        Sample(Out, Primary, Time);
        FAnimationPoseData Data(Out);
        if (Secondary && Blend > 0)
        {
            FPoseContext Other(Out); Sample(Other, Secondary, OtherTime);
            FAnimationPoseData OtherData(Other);
            FAnimationRuntime::BlendTwoPosesTogetherInPlace(Data, OtherData, 1.f - Blend);
        }
        if (Weight < 1 && Root)
        {
            FPoseContext Ground(Out); Ground.ResetToRefPose();
            if(bReturnToGraph) EvaluateAnimationNode_WithRoot(Ground, Root);
            else for(const auto Id : Ground.Pose.ForEachBoneIndex())
            {
                const int32 MeshIndex = Ground.Pose.GetBoneContainer().MakeMeshPoseIndex(Id).GetInt();
                if(GroundLocalPose.IsValidIndex(MeshIndex)) Ground.Pose[Id] = GroundLocalPose[MeshIndex];
            }
            FAnimationPoseData GroundData(Ground);
            FAnimationRuntime::BlendTwoPosesTogetherInPlace(Data, GroundData, Weight);
        }
        if(bReturnToGraph || LastRung < 0) return true;

        const float SideRailCurveW = bCurveSideRailRight ? Out.Curve.Get(NAME_IK_SideRail_R) : 0.f;
        const float EffectiveSideRailW = bSideRailRight ? SideRailWeight : SideRailCurveW;
        const float CurveW[2] = {
            FMath::Clamp(Out.Curve.Get(NAME_IK_Hand_L), 0.f, 1.f),
            FMath::Clamp(Out.Curve.Get(NAME_IK_Hand_R), 0.f, 1.f)
        };

        FCSPose<FCompactPose> FK; FK.InitPose(Out.Pose);
        const auto& Bones = Out.Pose.GetBoneContainer();
        static const FName Joints[] = {TEXT("hand_l"), TEXT("hand_r"), TEXT("foot_l"), TEXT("foot_r")};

        for(int Side = 0; Side < 2; ++Side)
        {
            const auto Hand = Bones.MakeCompactPoseIndex(FMeshPoseBoneIndex(Bones.GetPoseBoneIndexForBoneName(Joints[Side])));
            if(Hand.IsValid()) SolveHand(Out, FK, Side, Hand, CurveW[Side], EffectiveSideRailW);
        }
        for(int FootSide = 0; FootSide < 2; ++FootSide)
        {
            const auto Foot = Bones.MakeCompactPoseIndex(FMeshPoseBoneIndex(Bones.GetPoseBoneIndexForBoneName(Joints[2 + FootSide])));
            if(Foot.IsValid()) SolveFoot(Out, FK, FootSide, Foot);
        }
        return true;
    }
};
}
FAnimInstanceProxy* USoulLadderAnimation::CreateAnimInstanceProxy(){return new FLadderProxy(this);}
void USoulLadderAnimation::DestroyAnimInstanceProxy(FAnimInstanceProxy* P){delete static_cast<FLadderProxy*>(P);}
