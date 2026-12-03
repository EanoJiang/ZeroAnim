#pragma once
#if WITH_DEV_AUTOMATION_TESTS
#include "CoreMinimal.h"
class USkeletalMeshComponent; class ASoulLadder; class UStaticMesh;
struct FLadderHandVertices
{
    TArray<int32> Indices[2];
    TArray<FIntVector> Triangles[2];
    void Bind(USkeletalMeshComponent* Skin);
    void Read(USkeletalMeshComponent* Skin,TArray<FVector> (&Out)[2]) const;
};
struct FLadderBarSurface
{
    struct FEdge {FVector2D A,B;};
    TArray<FEdge> Slice[121]; // Cross-sections every 0.5 cm along the usable center of the rung.
    void Build(const UStaticMesh* Mesh);
    double Distance(FVector P) const;
};
struct FLadderGripAudit
{
    FLadderHandVertices SkinVertices;
    FLadderBarSurface Surface[2];
    void Bind(ASoulLadder* Ladder,USkeletalMeshComponent* Skin);
    void Measure(ASoulLadder* Ladder,USkeletalMeshComponent* Skin,int Trip);

    bool bHasPrev=false;
    FName PrevTimeline=NAME_None;
    FVector PrevIKOffset[2]{FVector::ZeroVector,FVector::ZeroVector};
    FVector PrevFootIKOffset[2]{FVector::ZeroVector,FVector::ZeroVector};

    // Anti-yank & free-limb fidelity metrics:
    float MaxFreeIKOffsetCm=0;   // Must stay 0.000 cm whenever Attach == 0.
    float MaxIKStepCm=0;         // Max frame-to-frame change in IK offset (detects snaps/teleports).
    FString WorstIKStepInfo;
    float WorstBackwardIKX=0;    // Most negative X displacement applied by IK (detects backward arm yank).
    float MaxFootIKStepCm=0;     // Max frame-to-frame change in foot IK offset (detects foot IK snaps).
    FString WorstFootStepInfo;

    // Slide-down & climb-up contact metrics:
    float MaxSlideLeftX=-9999.f, WorstSlideRightXErr=0, WorstSlideRightYErr=0;
    float WorstUpDepth=0, WorstUpHoldGap=0, WorstUpWristDist=0, MaxUpHoldZPullCm=0;
    float WorstPalmBend=0, WorstAxialTwist=0;
    int32 Holds=0, StartHolds=0, EndHolds=0, SlideFrames=0, Frames=0;
};
#endif
