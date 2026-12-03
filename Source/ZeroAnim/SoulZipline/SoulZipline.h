#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/HUD.h"
#include "SoulZiplineAnimation.h"
#include "SoulZiplineCable.h"
#include "SoulZipline.generated.h"

class USplineComponent;
class USplineMeshComponent;
class UStaticMeshComponent;
class UAudioComponent;
class USoundBase;
class UForceFeedbackEffect;
DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FSoulZiplineMarker,ACharacter*,Character,FName,Marker);

UCLASS()
class ZEROANIM_API ASoulZipline : public AActor
{
    GENERATED_BODY()
public:
    ASoulZipline();
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Zipline|Chooser")
    TObjectPtr<UChooserTable> PhaseChooser;
    UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Transient, Category="Zipline|Chooser")
    TObjectPtr<const UZiplineActionAsset> ActiveAction;
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Zipline|Contact")
    FZiplineGripStyle GripStyle;
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Zipline|Motion")
    float EndDistance = 300.f;
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Zipline|Motion")
    float MaxSlideSpeed = 2400.f;

    const UZiplineActionAsset* GetActiveAction() const { return ActiveAction; }
    const UZiplineActionAsset* EvaluatePhaseChooser(const FZiplineChooserContext& Context) const;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Zipline")
    TObjectPtr<USplineComponent> Cable;
    // Exact mesh order of the cooked instance, including the knots and terminal segments.
    UPROPERTY(EditAnywhere, Category="Zipline")
    TArray<TObjectPtr<UStaticMesh>> SegmentMeshes;
    UPROPERTY(EditAnywhere, Category="Zipline")
    TObjectPtr<UMaterialInterface> RopeMaterial;
    UPROPERTY(EditAnywhere, Category="Zipline")
    TMap<FName,TObjectPtr<USoundBase>> Sounds;
    UPROPERTY(EditAnywhere, Category="Zipline")
    TObjectPtr<UForceFeedbackEffect> MountFeedback;
    UPROPERTY(EditAnywhere, Category="Zipline")
    TObjectPtr<UForceFeedbackEffect> SlideFeedback;
    /** PBZ timeline events in source-animation time, exposed for surrounding gameplay. */
    UPROPERTY(BlueprintAssignable, Category="Zipline")
    FSoulZiplineMarker OnTimelineMarker;

    UFUNCTION(BlueprintCallable, Category="Zipline")
    bool Interact(ACharacter* Character);
    bool CanUse(const ACharacter* Character) const;
    FVector GripPoint(bool bRight) const;
    FVector Rail(float Dist) const;
    float TrolleyDistance() const {return Distance;}
    FVector PromptAnchor() const;
    static USkeletalMeshComponent* PoseMesh(ACharacter* Character);
    bool IsBusy() const { return Phase != ESoulClip::Idle; }
    UFUNCTION(CallInEditor, Category="Zipline")
    void BuildCable();
    void ResetAtStart(ACharacter* Character);
    virtual void OnConstruction(const FTransform& Transform) override;
    virtual void Tick(float Dt) override;
protected:
    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;
    UFUNCTION(BlueprintNativeEvent, BlueprintCallable, Category="Zipline|Frame", meta=(BlueprintProtected, HideSelfPin="true", ToolTip="滑索每帧入口，由 Actor Tick 调用一次。"))
    void ZiplineTick(float DeltaSeconds);
    virtual void ZiplineTick_Implementation(float DeltaSeconds);

    UFUNCTION(BlueprintNativeEvent, BlueprintCallable, Category="Zipline|Frame", meta=(BlueprintProtected, HideSelfPin="true", ToolTip="按顺序更新绳索、输入、动作子步与双手接触。", ForceAsFunction))
    void UpdateZiplineAbility(float DeltaSeconds);
    virtual void UpdateZiplineAbility_Implementation(float DeltaSeconds);

    UFUNCTION(BlueprintCallable, Category="Zipline|Frame", meta=(BlueprintProtected, HideSelfPin="true", ToolTip="以本帧开始时的滑车位置和角色载荷推进绳索。"))
    void SimulateCable(float DeltaSeconds);

    UFUNCTION(BlueprintCallable, Category="Zipline|Frame", meta=(BlueprintProtected, HideSelfPin="true", ToolTip="将绳索形状与滑车位置写入场景组件。"))
    void UpdateGeometry();

    UFUNCTION(BlueprintCallable, Category="Zipline|Frame", meta=(BlueprintProtected, HideSelfPin="true", ToolTip="处理重置、失效角色和取消输入。返回是否继续推进当前动作。"))
    bool ProcessTraversalInput();

    UFUNCTION(BlueprintCallable, Category="Zipline|Frame", meta=(BlueprintProtected, HideSelfPin="true", ToolTip="每个动作子步最多 1/60 秒，低帧率时按序补足。"))
    void AdvanceTraversalSubsteps(float DeltaSeconds);

    UFUNCTION(BlueprintCallable, Category="Zipline|Frame", meta=(BlueprintProtected, HideSelfPin="true", ToolTip="使挂架贴合绳索并更新轮轴旋转。"))
    void UpdateTrolley();

    UFUNCTION(BlueprintCallable, Category="Zipline|Frame", meta=(BlueprintProtected, HideSelfPin="true", ToolTip="将同一滑车上的左右握点传给角色手部 IK。"))
    void ApplyGripTargets();

    UFUNCTION(BlueprintNativeEvent, BlueprintCallable, Category="Zipline|Entry", meta=(BlueprintProtected, HideSelfPin="true", ToolTip="建立入索时的姿势和移动状态，并选择正面或侧向接入。", ForceAsFunction))
    void StartTraversal();
    virtual void StartTraversal_Implementation();

    UFUNCTION(BlueprintCallable, Category="Zipline|Entry", meta=(BlueprintProtected, HideSelfPin="true", ToolTip="安排角色动画在滑索更新后求值。"))
    void PrepareRiderPose();

    UFUNCTION(BlueprintCallable, Category="Zipline|Entry", meta=(BlueprintProtected, HideSelfPin="true", ToolTip="保存碰撞与朝向状态，锁住移动输入。"))
    void LockRiderMovement();

    UFUNCTION(BlueprintCallable, Category="Zipline|Entry", meta=(BlueprintProtected, HideSelfPin="true", ToolTip="按角色朝向选择左转、右转或直接上索。"))
    void SelectEntryPhase();

    UFUNCTION(BlueprintNativeEvent, BlueprintCallable, Category="Zipline|Phase", meta=(BlueprintProtected, HideSelfPin="true", ToolTip="推进一个子步，并按本子步的阶段分派更新。", ForceAsFunction))
    void Step(float DeltaSeconds);
    virtual void Step_Implementation(float DeltaSeconds);

    UFUNCTION(BlueprintCallable, Category="Zipline|Phase", meta=(BlueprintProtected, HideSelfPin="true", ToolTip="推进源动画时钟，派发跨过的音效与事件，并输出原时刻。"))
    ESoulClip AdvancePhaseClock(float DeltaSeconds, float& PreviousTime);

    UFUNCTION(BlueprintCallable, Category="Zipline|Phase", meta=(BlueprintProtected, HideSelfPin="true", ToolTip="播放接入转身并衔接上索。"))
    void UpdateEntryTurn();

    UFUNCTION(BlueprintCallable, Category="Zipline|Phase", meta=(BlueprintProtected, HideSelfPin="true", ToolTip="校正起跳位移，抓稳后启动滑车。"))
    void UpdateMount(float DeltaSeconds);

    UFUNCTION(BlueprintCallable, Category="Zipline|Phase", meta=(BlueprintProtected, HideSelfPin="true", ToolTip="推进滑车、循环动作和末端切换。"))
    void UpdateRide(float DeltaSeconds, float PreviousTime);

    UFUNCTION(BlueprintCallable, Category="Zipline|Phase", meta=(BlueprintProtected, HideSelfPin="true", ToolTip="匹配脱索初速与落点，并恢复地面运动。"))
    void UpdateDismount(float PreviousTime);

    UFUNCTION(BlueprintNativeEvent, BlueprintCallable, Category="Zipline|Exit", meta=(BlueprintProtected, HideSelfPin="true", ToolTip="结束或中断滑索，依次恢复角色控制和姿势。", ForceAsFunction))
    void Release(bool bFinish);
    virtual void Release_Implementation(bool bFinish);

    UFUNCTION(BlueprintCallable, Category="Zipline|Exit", meta=(BlueprintProtected, HideSelfPin="true", ToolTip="停止摩擦声、接触效果和手柄反馈，解锁移动输入。"))
    void StopTraversalFeedback();

    UFUNCTION(BlueprintCallable, Category="Zipline|Exit", meta=(BlueprintProtected, HideSelfPin="true", ToolTip="恢复原碰撞、朝向和落地或下落模式。"))
    void RestoreRiderMovement(bool bFinish);

    UFUNCTION(BlueprintCallable, Category="Zipline|Exit", meta=(BlueprintProtected, HideSelfPin="true", ToolTip="恢复模板移动动画并清理本次滑索状态。"))
    void ClearRiderPose(bool bFinish);

private:
    FRotator Heading(float Dist) const;
    FVector Landing(ACharacter* Character) const;
    FVector WarpRoot(float Time, float Begin, float End) const;
    void EnterAction(const UZiplineActionAsset* Action);
    void ShowActiveAction();
    UPROPERTY(Transient) TObjectPtr<UAnimSequence> ClosedHandsClip;
    float ActiveWarpBegin = 0.f, ActiveWarpEnd = 0.f;
    bool bCanCancel = false;

    void Cue(FName Name, bool bLoop = false);
    void EventsBetween(float From, float To);
    UPROPERTY(Transient) TObjectPtr<ACharacter> Rider;
    UPROPERTY(Transient) TObjectPtr<USoulZiplineAnimation> Anim;
    UPROPERTY(VisibleAnywhere) TObjectPtr<UStaticMeshComponent> Trolley;
    UPROPERTY(Transient) TArray<TObjectPtr<USplineMeshComponent>> Pieces;
    UPROPERTY(Transient) TObjectPtr<USkeletalMeshComponent> Body;
    UPROPERTY(VisibleAnywhere) TObjectPtr<UStaticMeshComponent> Wheel;

    FSoulZiplineCable CablePhysics;
    FTransform TrolleyFrame() const;
    FVector HangingOrigin() const;

    void DriveTrolley(float Dt);
    float ExitSpeed=0, ExitTravel=0;

    UPROPERTY(Transient) TObjectPtr<UAudioComponent> Friction;
    UPROPERTY() TObjectPtr<class USoulZiplineTrail> ContactTrail;
    UPROPERTY(Transient) TObjectPtr<class UMaterialInstanceDynamic> WindMaterial;
    void HandleUseKey();
    TWeakObjectPtr<APlayerController> LockedController;
    UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Transient, Category="Zipline|State", meta=(AllowPrivateAccess="true"))
    ESoulClip Phase = ESoulClip::Idle;
    FVector PhaseOrigin, Target;
    FRotator PhaseHeading, EntryHeading;
    UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Transient, Category="Zipline|State", meta=(AllowPrivateAccess="true", DisplayName="Phase Time"))
    float Clock = 0;
    UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Transient, Category="Zipline|State", meta=(AllowPrivateAccess="true", DisplayName="Distance Along Cable"))
    float Distance = 0;
    UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Transient, Category="Zipline|State", meta=(AllowPrivateAccess="true", DisplayName="Trolley Speed"))
    float Speed = 0;
    bool bSavedOrient = true, bRestoredCollision = false;
    ECollisionResponse SavedDynamic = ECR_Block;
};

UCLASS()
class ZEROANIM_API ASoulZiplineGameMode : public AGameModeBase
{
    GENERATED_BODY()
public:
    ASoulZiplineGameMode();
    virtual void InitGame(const FString& MapName,const FString& Options,FString& Error) override;
private:
    void ConfigurePawn(AActor* Actor);
    UPROPERTY() TObjectPtr<USkeletalMesh> MannyMesh;
    UPROPERTY() TSubclassOf<UAnimInstance> MannyGraph;
};

UCLASS()
class ZEROANIM_API ASoulZiplineHUD : public AHUD
{
    GENERATED_BODY()
public:
    virtual void DrawHUD() override;
    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;
private:
    TSharedPtr<class FZiplinePromptDevice> PromptDevice;
    UPROPERTY(Transient) TObjectPtr<class UPlumPoleInteractPromptWidget> Prompt;
};
