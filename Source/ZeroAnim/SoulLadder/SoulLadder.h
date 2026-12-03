#pragma once
#include "GameFramework/Actor.h"
#include "../SoulZipline/SoulZipline.h"
#include "SoulLadderAnimation.h"
#include "SoulLadderTimeline.h"
#include "SoulLadder.generated.h"

class UPlumPoleInteractPromptWidget;
class UInstancedStaticMeshComponent;

class UChooserTable;

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FLadderEvent, FName, EventName);

UCLASS()
class ZEROANIM_API ASoulLadder : public AActor
{
    GENERATED_BODY()
public:
    ASoulLadder();
    virtual void Tick(float DeltaSeconds) override;
    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;
    virtual void OnConstruction(const FTransform& Transform) override;

    UFUNCTION(BlueprintImplementableEvent, Category="Ladder") void LadderTick(float DeltaSeconds);
    UFUNCTION(BlueprintCallable, Category="Ladder",meta=(DisplayName="Check Rider and Input Device")) void ReadClimbInput();
    UFUNCTION(BlueprintCallable, Category="Ladder",meta=(DisplayName="Advance Original Ladder Timeline")) void AdvanceClimbDistance(float DeltaSeconds);
    UFUNCTION(BlueprintCallable, Category="Ladder",meta=(DisplayName="Evaluate Root Motion and Pose")) void EvaluateRoutePose();
    UFUNCTION(BlueprintCallable, Category="Ladder") void SetHandAndFootContacts();
    UFUNCTION(BlueprintCallable, Category="Ladder") void ResolveLanding();
    UFUNCTION(BlueprintCallable, Category="Ladder") void RefreshInteractionPrompt();

    UPROPERTY(VisibleInstanceOnly,BlueprintReadOnly,Transient,Category="Ladder") FName TimelineName;
    UPROPERTY(VisibleInstanceOnly,BlueprintReadOnly,Transient,Category="Ladder") float SourceTime=0;
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Ladder|Chooser") TObjectPtr<UChooserTable> PhaseChooser;
    UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Transient, Category="Ladder|Chooser") TObjectPtr<const ULadderActionAsset> ActiveAction;
    const ULadderActionAsset* GetActiveAction() const { return ActiveAction; }
    const FLadderTimeline* FindActiveTimeline() const;
    const ULadderActionAsset* EvaluatePhaseChooser(const FLadderChooserContext& Context) const;

    UPROPERTY(EditAnywhere,Category="Ladder") TMap<FName,FLadderTimeline> Timelines;
    UPROPERTY(EditAnywhere,Category="Ladder") TMap<FName,TObjectPtr<class UForceFeedbackEffect>> Feedback;
    UPROPERTY(VisibleInstanceOnly,BlueprintReadOnly,Transient,Category="Ladder") double HeightOnLadder = 0;
    UPROPERTY(VisibleInstanceOnly,BlueprintReadOnly,Transient,Category="Ladder") float Axis = 0;
    UPROPERTY(VisibleInstanceOnly,BlueprintReadOnly,Transient,Category="Ladder") ELadderBand Band = ELadderBand::Ground;
    UPROPERTY(VisibleInstanceOnly,BlueprintReadOnly,Transient,Category="Ladder") FName LastTraversalEvent;
    UPROPERTY(VisibleInstanceOnly,BlueprintReadOnly,Transient,Category="Ladder") int32 EventsIssued=0;
    UPROPERTY(BlueprintAssignable,Category="Ladder") FLadderEvent OnLadderEvent;
    UPROPERTY(EditAnywhere,Category="Ladder") TObjectPtr<UStaticMesh> SectionMesh;
    UPROPERTY(EditAnywhere,Category="Ladder") TObjectPtr<UStaticMesh> TopMesh;
    UPROPERTY(EditAnywhere,Category="Ladder") TMap<FName,TObjectPtr<USoundBase>> Sounds;
    UPROPERTY(EditAnywhere,Category="Ladder") TMap<FName,TObjectPtr<UAnimSequence>> MannyClips;
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Ladder") TSubclassOf<USoulLadderAnimation> LadderAnimGraph;
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Ladder") TObjectPtr<UAnimSequence> GripPose;
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Ladder") FLadderContactStyle ContactStyle;
    UPROPERTY(VisibleInstanceOnly,BlueprintReadOnly,Transient,Category="Ladder") TObjectPtr<ACharacter> Rider;

    UPROPERTY(EditAnywhere,Category="Ladder",meta=(ClampMin="350")) float LandingHeight=1704;
    UPROPERTY(EditAnywhere,Category="Ladder") float DistanceToEnd=230;
    // Bidirectional mid-climb reverse controls: hold opposite vertical input >= ReverseDebounceTime to smoothly reverse direction.
    UPROPERTY(EditAnywhere,Category="Ladder|Control") bool bAllowMidClimbReverse=true;
    UPROPERTY(EditAnywhere,Category="Ladder|Control",meta=(ClampMin="0.02",ClampMax="0.60")) float ReverseDebounceTime=0.08f;
    UPROPERTY(EditAnywhere,Category="Ladder|Control",meta=(ClampMin="0.10",ClampMax="1.00")) float ReverseCooldown=0.30f;
    UPROPERTY(EditAnywhere,Category="Ladder|Control",meta=(ClampMin="0.10",ClampMax="0.90")) float ReverseInputThreshold=0.35f;
    UPROPERTY(EditAnywhere,Category="Ladder|Control",meta=(ClampMin="0.18",ClampMax="0.70")) float DownBrakeDuration=0.30f;
    UPROPERTY(VisibleInstanceOnly,BlueprintReadOnly,Transient,Category="Ladder|Control") bool bBrakingFromDown=false;
    // Enabled by the recorded shoulder-view route. Keep the authored ladder socket available for other policies.
    UPROPERTY(EditAnywhere,Category="Ladder|Camera") bool bKeepShoulderComposition=true;
    FVector Deck(bool bUpper) const;
private:
    void AttachAtEnd();
    void Release();
    void Emit(FName Name, FName Sound=NAME_None);
    int32 NearbyEnd(ACharacter* Pawn) const;
    struct FSelectedPhase
    {
        const ULadderActionAsset* Action = nullptr;
        const FLadderTimeline* Track = nullptr;
        UAnimSequence* DisplayClip = nullptr;
        FName Name;
        ELadderActionRole Role = ELadderActionRole::BottomEntry;
        ELadderBand Band = ELadderBand::Ground;
        bool IsValid() const { return Track && Track->Source && Track->Duration > 0.f && DisplayClip; }
    };
    struct FLadderLeapPlan
    {
        float Start, End, HintSwitchTime, LatchTime;
        int32 HandSide, Rung;
        double IncrementalDeltaZ;
    };
    FSelectedPhase SelectPhase(ELadderQueryPhase Phase, bool Down) const;
    void BeginAction(const FSelectedPhase& Selected, float Cursor=-1.f, float Blend=-1.f, bool bResume=false);
    void BeginTimeline(const FSelectedPhase& Selected, float Cursor, float Blend, bool bResume);
    void StartPhase(const FSelectedPhase& Selected, float Cursor, float Blend, bool bResume);
    ELadderActionRole GetRole() const { return ActiveAction ? ActiveAction->Role : LegacyRole; }
    void BuildLeapPlan(const FLadderTimeline& Track, float StartTime);
    int32 LeapHint(int32 Side, float Cursor, int32 Default) const;
    bool IsInReverseGrabWindow(float PrevT, float CurT) const;
    FLadderChooserContext RideContext;
    ELadderActionRole LegacyRole = ELadderActionRole::BottomEntry;
    UPROPERTY(Transient) TObjectPtr<UAnimSequence> ActiveClip;
    TArray<FLadderLeapPlan> ActiveLeaps;
    int32 HandoffRightRung = -1;
    UPROPERTY() TObjectPtr<UInstancedStaticMeshComponent> Sections;
    UPROPERTY() TObjectPtr<UStaticMeshComponent> Cap;
    UPROPERTY(Transient) TObjectPtr<USkeletalMeshComponent> Body;
    UPROPERTY(Transient) TObjectPtr<USoulLadderAnimation> Anim;
    UPROPERTY(Transient) TObjectPtr<UPlumPoleInteractPromptWidget> Prompt;
    TWeakObjectPtr<APlayerController> Controller;
    TWeakObjectPtr<class USpringArmComponent> TransitionArm;
    FVector PhaseOrigin, Position, SavedSocket, CachedRootStart=FVector::ZeroVector, BrakeXYDelta=FVector::ZeroVector;
    FVector RootTravel(float T) const;
    void StartReverseToDown();
    void StartBrakeFromDown();
    void ResumeUpFromBrake();
    void DispatchEvents(float From,float To);
    void StopSlide();
    void EvaluatePosition();
    UPROPERTY(Transient) TObjectPtr<class UAudioComponent> SlideAudio;
    void UpdateCamera(float DeltaSeconds);
    FQuat GroundRotation;
    float SavedLagLimit=0, SavedArmLength=350.f;
    float PriorClipTime=0, PriorClipRate=1.f, BlendAge=0, ActiveBlendIn=0.25f, CachedEntryCursor=0.f;
    float CameraBaseYaw=0, LastCameraYaw=0, CameraBasePitch=0, LastCameraPitch=0, CameraYawTravel=0;
    double PrevPosZ=0.0, CurrentVelZ=0.0, InertiaVelZ=0.0;
    float InertiaAge=0.f, InertiaDuration=0.f;
    float ReverseInputAge=0.f, ReverseCooldownLeft=0.f;
    float BrakeAge=0.f, BrakeDuration=0.30f;
    float ResumeRateRampAge=1.f, ResumeRateRampDuration=0.18f;
    int32 LatchedLeftRung=-1;
    bool bNextAlternateTop=true, bReface=false, bSavedLocationLag=false, bPromptHiddenForRide=false;
    bool bPendingUpReverse=false, bReversingToDown=false;
    const TArray<FLadderMotionKey>& MotionKeys(const FLadderTimeline& Track) const;
    UPROPERTY(Transient) TObjectPtr<UAnimSequence> PriorClip;
    int32 OriginalLOD=0;
    bool bDescending=false, bExiting=false, bAtBoundary=false, bCanCancel=false, bOrient=true, bYaw=false, bPad=false, bCameraWasTicking=false;
    ECollisionEnabled::Type SavedCollision=ECollisionEnabled::QueryAndPhysics;
};

UCLASS()
class ZEROANIM_API ASoulLadderGameMode : public ASoulZiplineGameMode
{
    GENERATED_BODY()
public:
    ASoulLadderGameMode();
};










