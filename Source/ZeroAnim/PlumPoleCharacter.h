#pragma once

#include "AlphaBlend.h"
#include "CoreMinimal.h"
#include "GameFramework/Character.h"
#include "PlumPoleInteractPromptWidget.h"
#include "PlumPoleTraversalComponent.h"
#include "PlumPoleTypes.h"
#include "PlumPoleCharacter.generated.h"

class UAnimSequence;
class UCameraComponent;
class UMirrorDataTable;
class UInputAction;
class UInputMappingContext;
class UEnhancedInputLocalPlayerSubsystem;
class UPlumPoleInteractPromptWidget;
class USpringArmComponent;
class UWidgetComponent;
class FPlumPoleInputDeviceProcessor;
struct FInputActionValue;
struct FPlumPoleAnimationFrame;

UCLASS(Blueprintable)
class ZEROANIM_API APlumPoleCharacter : public ACharacter
{
    GENERATED_BODY()

public:
    APlumPoleCharacter();

    virtual void Jump() override;
    virtual void Tick(float DeltaSeconds) override;
    FPlumPoleAnimationFrame GetTraversalAnimationFrame() const;

#pragma region 全局变量：跳桩帧上下文与状态镜像
    /** 本帧 Tick 的 DeltaTime（供蓝图 UpdatePlumPoleSystem 各步骤共享） */
    UPROPERTY(Transient, BlueprintReadWrite, Category = "Plum Pole|State")
    float TickDeltaTime = 0.0f;

    /** 本帧最近一次 2D 移动输入（IA_Move） */
    UPROPERTY(Transient, BlueprintReadWrite, Category = "Plum Pole|State")
    FVector2D CachedPoleMoveInput2D = FVector2D::ZeroVector;

    /** 本帧按 ControlRotation 旋转后的世界移动方向 */
    UPROPERTY(Transient, BlueprintReadWrite, Category = "Plum Pole|State")
    FVector CachedPoleMoveWorldDir = FVector::ZeroVector;

    /** 当前跳桩能力是否处于激活态（与 PlumPoleTraversal 同步镜像） */
    UPROPERTY(Transient, BlueprintReadWrite, Category = "Plum Pole|State")
    bool bIsPoleAbilityActive = false;

    /** 当前跳桩高层状态（Grounded / Entering / Perched / Hopping / Dismounting） */
    UPROPERTY(Transient, BlueprintReadWrite, Category = "Plum Pole|State")
    EPlumPoleTraversalState CurrentTraversalState = EPlumPoleTraversalState::Grounded;

    /** 当前活跃的 PBZ 时间轴（None / Dash / Jump_L / Jump_R / Idle_L / Idle_R / JumpToPlatform_L / JumpToPlatform_R / JumpOff） */
    UPROPERTY(Transient, BlueprintReadWrite, Category = "Plum Pole|State")
    EPlumPoleTimeline CurrentActiveTimeline = EPlumPoleTimeline::None;

    /** 当前动作阶段（None / Act / Combo / Cancel） */
    UPROPERTY(Transient, BlueprintReadWrite, Category = "Plum Pole|State")
    EPlumPoleActionPhase CurrentActionPhase = EPlumPoleActionPhase::None;

    /** 当前活跃时间轴源动画时间（秒） */
    UPROPERTY(Transient, BlueprintReadWrite, Category = "Plum Pole|State")
    float ActiveTimelineTime = 0.0f;

    /** 当前活跃时间轴实时播放倍率 */
    UPROPERTY(Transient, BlueprintReadWrite, Category = "Plum Pole|State")
    float ActiveTimelineRate = 1.0f;

    /** 当前脚下站立木桩引用 */
    UPROPERTY(Transient, BlueprintReadWrite, Category = "Plum Pole|State")
    TObjectPtr<APlumPoleActor> CurrentStandingPoleRef;

    /** 当前目标木桩引用 */
    UPROPERTY(Transient, BlueprintReadWrite, Category = "Plum Pole|State")
    TObjectPtr<APlumPoleActor> CurrentTargetPoleRef;

    /** 当前桩上相机叠加是否处于激活期望态 */
    UPROPERTY(Transient, BlueprintReadWrite, Category = "Plum Pole|Camera")
    bool bPoleCameraAdditiveActive = false;

    /** 最近一次时间轴切换的完整上下文 */
    UPROPERTY(Transient, BlueprintReadWrite, Category = "Plum Pole|Animation")
    FPlumPoleTimelineContext LastTimelineContext;

    /** 最近一次桩顶交互提示查询结果 */
    UPROPERTY(Transient, BlueprintReadWrite, Category = "Plum Pole|UI")
    FPlumPolePromptQueryResult LastPromptQueryResult;

    /** 当为 true 时由角色蓝图 EventGraph 的 EnhancedInputAction 节点驱动 IA_Move / IA_PoleFlip，避免 C++ 重复绑定 */
    UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category = "Plum Pole|Orchestration")
    bool bUseBlueprintInputEvents = false;
#pragma endregion

#pragma region 顶层整合节点：跳桩系统入口
    /** 整合节点：每帧完整更新跳桩系统（缓存帧状态 -> 推进时间轴 -> 平滑相机 -> 刷新交互提示 -> 清理单帧输入） */
    UFUNCTION(BlueprintCallable, Category = "Plum Pole", meta = (HideSelfPin = "true"))
    void UpdatePlumPoleSystem_Native(float DeltaSeconds);

    /** 整合节点：处理跳跃键（地面优先上桩否则普通跳跃；桩上尝试主动 JumpOff） */
    UFUNCTION(BlueprintCallable, Category = "Plum Pole|Input", meta = (HideSelfPin = "true"))
    bool HandlePlumPoleJump_Native();

    /** 整合节点：处理 2D 移动输入（缓存世界方向 -> 落地移动打断 -> 350cm 近跳 -> 500cm 远跨回退） */
    UFUNCTION(BlueprintCallable, Category = "Plum Pole|Input", meta = (HideSelfPin = "true"))
    bool HandlePlumPoleMove_Native(FVector2D InputAxis2D);

    /** 整合节点：处理远跨/翻桩输入（PreJump/CanDash 判定 -> Act 期预输入缓冲 -> 500cm 最远选桩 -> Dash） */
    UFUNCTION(BlueprintCallable, Category = "Plum Pole|Input", meta = (HideSelfPin = "true"))
    bool HandlePlumPoleDash_Native(FVector PreferredDirection = FVector::ZeroVector);
#pragma endregion

#pragma region 内部逻辑节点：每帧更新
    /** then_0：缓存本帧 DeltaTime、角色移动输入与蓝图驱动标记 */
    UFUNCTION(BlueprintCallable, Category = "Plum Pole|Tick", meta = (HideSelfPin = "true"))
    void CachePlumPoleFrameState(float DeltaSeconds);

    /** then_1：推进跳桩时间轴（RK2 变速、子步事件、SkewWarp/JumpOff 与音效）并同步状态镜像 */
    UFUNCTION(BlueprintCallable, Category = "Plum Pole|Tick", meta = (HideSelfPin = "true"))
    void StepPlumPoleTraversal(float DeltaSeconds);

    /** then_2：执行 0.5s SmoothStep 桩上相机增量臂长与 SocketOffset 平滑过渡 */
    UFUNCTION(BlueprintCallable, Category = "Plum Pole|Camera", meta = (HideSelfPin = "true"))
    void UpdatePlumPoleCameraBlend(float DeltaSeconds);

    /** then_3：更新双区（Virtual/InputAction）与离屏箭头交互提示 UI */
    UFUNCTION(BlueprintCallable, Category = "Plum Pole|UI", meta = (HideSelfPin = "true"))
    void UpdatePlumPoleInteractPrompt(float DeltaSeconds);

    /** then_4：清理本帧单次方向输入缓存（防止松键后跨帧残留） */
    UFUNCTION(BlueprintCallable, Category = "Plum Pole|Tick", meta = (HideSelfPin = "true"))
    void ConsumePlumPoleFrameInputs();

    /** 同步 UPlumPoleTraversalComponent 运行时状态到角色蓝图可读全局变量 */
    UFUNCTION(BlueprintCallable, Category = "Plum Pole|State", meta = (HideSelfPin = "true"))
    void SyncPlumPoleStateMirror();
#pragma endregion

#pragma region 内部逻辑节点：跳跃与上桩与主动跳下
    /** 条件判定：是否满足从地面尝试上桩的前置条件 */
    UFUNCTION(BlueprintPure, Category = "Plum Pole|Input")
    bool CanEnterPlumPoleFromGround() const;

    /** 目标筛选：按 500cm / 90° 扇形 / 2D 最近查找当前可进入木桩（不含出口桩） */
    UFUNCTION(BlueprintPure, Category = "Plum Pole|Targeting")
    APlumPoleActor* FindGroundEntryPoleTarget() const;

    /** 执行动作：从地面激活跳桩能力并跃上指定木桩 */
    UFUNCTION(BlueprintCallable, Category = "Plum Pole|Actions", meta = (HideSelfPin = "true"))
    bool ExecutePlumPoleGroundEntry(APlumPoleActor* TargetPole);

    /** 条件判定：桩上按跳跃键是否允许触发主动 JumpOff */
    UFUNCTION(BlueprintPure, Category = "Plum Pole|Input")
    bool CanActiveJumpOffPlumPole() const;

    /** 执行动作：在桩上触发主动后翻跳下（JumpOff） */
    UFUNCTION(BlueprintCallable, Category = "Plum Pole|Actions", meta = (HideSelfPin = "true"))
    bool ExecutePlumPoleActiveJumpOff();

    /** 执行动作：直接执行标准第三人称地面跳跃（调用 ACharacter::Jump） */
    UFUNCTION(BlueprintCallable, Category = "Plum Pole|Actions", meta = (HideSelfPin = "true"))
    void ExecuteStandardGroundJump();
#pragma endregion

#pragma region 内部逻辑节点：桩上移动近跳与远跨翻桩
    /** 输入转换：将 2D 轴向输入按 ControlRotation 转为世界方向并写入缓存 */
    UFUNCTION(BlueprintCallable, Category = "Plum Pole|Input", meta = (HideSelfPin = "true"))
    bool CachePlumPoleMoveInput2D(FVector2D InputAxis2D, FVector& OutWorldDirection);

    /** 落地打断：若处于下桩时间轴的 CancelByMoveInput 窗口，立即打断并交还地面移动 */
    UFUNCTION(BlueprintCallable, Category = "Plum Pole|Actions", meta = (HideSelfPin = "true"))
    bool TryCancelPoleExitByMoveInput();

    /** 条件判定：当前是否满足 PBZ CanMove() 放行条件 */
    UFUNCTION(BlueprintPure, Category = "Plum Pole|Input")
    bool CanPerformPlumPoleMove() const;

    /** 近跳选桩：按 350cm / 90° 扇形 / 2D 最近选择下一根木桩 */
    UFUNCTION(BlueprintPure, Category = "Plum Pole|Targeting")
    APlumPoleActor* SelectNearPlumPoleTarget(FVector MoveWorldDirection) const;

    /** 执行动作：按 LeftOrRight 交替执行近跳（Jump_L / Jump_R，连跳 0.32s 起播） */
    UFUNCTION(BlueprintCallable, Category = "Plum Pole|Actions", meta = (HideSelfPin = "true"))
    bool ExecuteNearPlumPoleHop(APlumPoleActor* NearPole);

    /** 条件判定：当前是否处于 PreJump 提前取消期或满足 CanDash() */
    UFUNCTION(BlueprintPure, Category = "Plum Pole|Input")
    bool CanPerformPlumPoleDashOrPreJump() const;

    /** 预输入缓冲：Act 阶段记录远跨缓冲，Combo 首帧自动消费 */
    UFUNCTION(BlueprintCallable, Category = "Plum Pole|Input", meta = (HideSelfPin = "true"))
    bool TryBufferPlumPoleDashDuringAct();

    /** 方向决策：按 PreferredDirection -> LastInputVector -> ControlRotation 解析远跨方向 */
    UFUNCTION(BlueprintPure, Category = "Plum Pole|Targeting")
    FVector ResolvePlumPoleDashDirection(FVector PreferredDirection) const;

    /** 远跨选桩：按 500cm / 90° 扇形 / 2D 最远选择下一根木桩 */
    UFUNCTION(BlueprintPure, Category = "Plum Pole|Targeting")
    APlumPoleActor* SelectFarPlumPoleTarget(FVector DashWorldDirection) const;

    /** 执行动作：执行远跨 Dash（含 PreJump 事务取消与连跳 0.20s 起播偏移） */
    UFUNCTION(BlueprintCallable, Category = "Plum Pole|Actions", meta = (HideSelfPin = "true"))
    bool ExecuteFarPlumPoleDash(APlumPoleActor* FarPole);
#pragma endregion

#pragma region 内部逻辑节点：时间轴动画切换与相机响应与交互提示拆分
    /** 根据目标时间轴解析并写入 ActivePoleAnimation（内部调用可重写的 ChooseTimelinePlayback） */
    UFUNCTION(BlueprintCallable, Category = "Plum Pole|Animation", meta = (HideSelfPin = "true"))
    void ResolveTimelinePlaybackAsset(EPlumPoleTimeline NewTimeline, float StartTimeSeconds);

    /** 将 ActivePoleAnimation 推送至 UPlumPoleAnimInstance 底层多层混合代理 */
    UFUNCTION(BlueprintCallable, Category = "Plum Pole|Animation", meta = (HideSelfPin = "true"))
    void PushTimelinePlaybackToAnimInstance(const FPlumPoleTimelineContext& Context);

    /** 启动桩上相机 0.5s 增量平滑目标（入桩叠加 / 下桩 0.8987s 淡回） */
    UFUNCTION(BlueprintCallable, Category = "Plum Pole|Camera", meta = (HideSelfPin = "true"))
    void StartPlumPoleCameraBlend(bool bEnablePoleCamera);

    /** 条件判定：当前是否允许显示桩顶交互提示（仅地面未激活跳桩时） */
    UFUNCTION(BlueprintPure, Category = "Plum Pole|UI")
    bool CanShowPoleInteractPrompt() const;

    /** 目标查询：执行双区（InputAction 500cm / Virtual 900cm）与离屏投影计算 */
    UFUNCTION(BlueprintCallable, Category = "Plum Pole|UI", meta = (HideSelfPin = "true"))
    FPlumPolePromptQueryResult QueryPoleInteractPromptTarget();

    /** 视觉应用：将查询结果同步到 UPlumPoleInteractPromptWidget 并推进 60k-tick 过渡动画 */
    UFUNCTION(BlueprintCallable, Category = "Plum Pole|UI", meta = (HideSelfPin = "true"))
    void ApplyPoleInteractPromptResult(const FPlumPolePromptQueryResult& QueryResult, float DeltaSeconds);
#pragma endregion

#pragma region 蓝图可重写事件：时间轴与相机与动画选择回调
    /** 每帧跳桩更新事件（由 PlumPoleTraversal 在 CharacterMovement 之后、SkeletalMesh 之前准时触发，默认执行 UpdatePlumPoleSystem_Native） */
    UFUNCTION(BlueprintNativeEvent, BlueprintCallable, Category = "Plum Pole|Events")
    void OnPlumPoleTick(float DeltaSeconds);
    virtual void OnPlumPoleTick_Implementation(float DeltaSeconds);

    /** 时间轴切换事件（类似 NPCAvoidanceSystem 的跨层蓝图事件，默认依次执行选动画并推送到 AnimInstance） */
    UFUNCTION(BlueprintNativeEvent, BlueprintCallable, Category = "Plum Pole|Events")
    void OnPoleTimelineSwitched(const FPlumPoleTimelineContext& Context);
    virtual void OnPoleTimelineSwitched_Implementation(const FPlumPoleTimelineContext& Context);

    /** 桩上相机叠加状态变化事件（默认调用 StartPlumPoleCameraBlend） */
    UFUNCTION(BlueprintNativeEvent, BlueprintCallable, Category = "Plum Pole|Events")
    void OnPoleCameraAdditiveTriggered(bool bEnablePoleCamera);
    virtual void OnPoleCameraAdditiveTriggered_Implementation(bool bEnablePoleCamera);

    /** Select playback for an exact PBZ timeline (Dash, Jump_L/R, Idle_L/R, JumpToPlatform_L/R, JumpOff). */
    UFUNCTION(BlueprintNativeEvent, BlueprintCallable, Category = "Plum Pole|Animation")
    FPlumPolePlayback ChooseTimelinePlayback(EPlumPoleTimeline Timeline, float StartTimeSeconds) const;
#pragma endregion

#pragma region 常用只读查询与诊断接口
    UFUNCTION(BlueprintPure, Category = "Plum Pole")
    bool IsPoleAbilityActive() const;

    UFUNCTION(BlueprintPure, Category = "Plum Pole|Animation")
    UAnimSequence* GetSequenceForTimeline(EPlumPoleTimeline Timeline) const;

    UFUNCTION(BlueprintPure, Category = "Plum Pole|UI")
    bool IsUsingGamepad() const { return bUsingGamepad; }

    UFUNCTION(BlueprintCallable, Category = "Plum Pole|UI")
    void SetUsingGamepadForPrompt(bool bInUsingGamepad);

    UFUNCTION(BlueprintPure, Category = "Plum Pole|UI")
    bool IsInteractPromptVisible() const { return PromptAlpha > 0.05f && PromptTargetPole.IsValid(); }

    UFUNCTION(BlueprintPure, Category = "Plum Pole|UI")
    APlumPoleActor* GetInteractPromptPole() const { return PromptTargetPole.Get(); }

    UFUNCTION(BlueprintPure, Category = "Plum Pole|UI")
    EPlumPoleInteractUIState GetInteractPromptUIState() const { return CurrentPromptUIState; }

    UFUNCTION(BlueprintPure, Category = "Plum Pole|UI")
    UPlumPoleInteractPromptWidget* GetInteractPromptWidget() const;

    UFUNCTION(BlueprintCallable, Category = "Plum Pole|UI")
    void SetInteractPromptInCombat(bool bInCombat);

    UFUNCTION(BlueprintCallable, Category = "Plum Pole|UI")
    void SetInteractPromptGamepadStyle(EPlumPoleGamepadIconStyle InStyle);

    /** 诊断计数：记录蓝图 Event Tick 实际驱动 CachePlumPoleFrameState 的次数 */
    UFUNCTION(BlueprintPure, Category = "Plum Pole|Diagnostics")
    int32 GetBlueprintPlumPoleTickCount() const { return BlueprintPlumPoleTickCount; }

    /** 诊断计数：记录时间轴事件回调触发次数 */
    UFUNCTION(BlueprintPure, Category = "Plum Pole|Diagnostics")
    int32 GetTimelineSwitchEventCount() const { return TimelineSwitchEventCount; }

    /** Legacy input response hook kept for Blueprint compatibility. */
    UFUNCTION(BlueprintNativeEvent, BlueprintPure, Category = "Plum Pole|Input")
    EPlumPoleInputResponse SelectPoleInputResponse(EPlumPoleTraversalState State, bool bFlipRequested, bool bCanChainFromGround) const;

    /** Legacy candidate scorer hook kept for Blueprint compatibility (unused by PBZ 1:1 selector). */
    UFUNCTION(BlueprintNativeEvent, BlueprintPure, Category = "Plum Pole|Targeting")
    float ScorePoleCandidate(float DirectionAlignment, float HorizontalDistance, float HeightDelta, float SearchRadius) const;

    /** Legacy state-based animation selector kept for Blueprint compatibility. */
    UFUNCTION(BlueprintNativeEvent, BlueprintCallable, Category = "Plum Pole|Animation")
    FPlumPolePlayback SelectPoleAnimation(EPlumPoleTraversalState State, EPlumPoleTraversalState PreviousState,
        bool bRightSupport, bool bPoleFlip, bool bShortExit, bool bChainedHop) const;
#pragma endregion

protected:
    virtual void SetupPlayerInputComponent(UInputComponent* PlayerInputComponent) override;
    virtual void NotifyControllerChanged() override;
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
    virtual void BeginPlay() override;

private:
    UPROPERTY(EditDefaultsOnly, Category = "Plum Pole|Input")
    TObjectPtr<UInputMappingContext> PoleInputMappingContext;

    UPROPERTY(EditDefaultsOnly, Category = "Plum Pole|Input")
    TObjectPtr<UInputAction> PoleFlipInputAction;

    /** Axis2D movement action (default /Game/Input/Actions/IA_Move) routed to PBZ OnMove2D. */
    UPROPERTY(EditDefaultsOnly, Category = "Plum Pole|Input")
    TObjectPtr<UInputAction> PoleMoveInputAction;

    TWeakObjectPtr<UEnhancedInputLocalPlayerSubsystem> PoleInputOwner;
    TSharedPtr<FPlumPoleInputDeviceProcessor> InputDeviceProcessor;
    void RegisterInputDeviceDetector();
    void UnregisterInputDeviceDetector();
    void RemovePoleInputContext();
    void HandlePoleFlipInput();
    void HandlePoleMoveInput(const FInputActionValue& Value);
    void ResolveActiveCameraComponents();
    void ReconcileCameraSpringArmOwner(USpringArmComponent* ActiveArm);
    void RestoreAppliedCameraAdditive();
    UPlumPoleInteractPromptWidget* EnsureInteractPromptWidgetReady();

    UFUNCTION()
    void OnTimelineChanged(EPlumPoleTimeline PreviousTimeline, EPlumPoleTimeline NewTimeline,
        float StartTimeSeconds, float PreviousAnimTimeSeconds, float OutgoingRate, bool bNaturalAutoBlendOut);

    UFUNCTION()
    void OnCameraAdditiveChanged(bool bEnablePoleCamera);

    UPROPERTY(Transient, VisibleInstanceOnly, BlueprintReadOnly, Category = "Plum Pole|Animation",
        meta = (AllowPrivateAccess = "true"))
    FPlumPolePlayback ActivePoleAnimation;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Plum Pole", meta = (AllowPrivateAccess = "true"))
    TObjectPtr<UPlumPoleTraversalComponent> PlumPoleTraversal;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Plum Pole|UI", meta = (AllowPrivateAccess = "true"))
    TObjectPtr<UWidgetComponent> InteractPromptComponent;

    UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category = "Plum Pole|UI", meta = (AllowPrivateAccess = "true"))
    TSubclassOf<UPlumPoleInteractPromptWidget> InteractPromptWidgetClass;

    UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category = "Plum Pole|UI", meta = (AllowPrivateAccess = "true"))
    bool bShowInteractPrompt = true;

    /** Vertical offset (cm) above pole StandPoint (crown) for Screen-space PBZ prompt placement. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category = "Plum Pole|UI", meta = (AllowPrivateAccess = "true"))
    float PolePromptCrownOffsetZ = 18.0f;

    /** Outer PBZ awareness radius (cm) showing the hollow white Virtual ring before entering 500 cm InputAction range. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category = "Plum Pole|UI", meta = (AllowPrivateAccess = "true", ClampMin = "0"))
    float InteractPromptVirtualRadius = 900.0f;

    /** Full horizontal view cone (deg) around camera forward for outer Virtual awareness (0 = 360 deg). */
    UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category = "Plum Pole|UI", meta = (AllowPrivateAccess = "true", ClampMin = "0", ClampMax = "360"))
    float InteractPromptVirtualViewAngle = 150.0f;

    /** Drive VirtualScreen / InputActionScreen directional arrow when tracked pole projects outside viewport safe margin. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category = "Plum Pole|UI", meta = (AllowPrivateAccess = "true"))
    bool bEnableOffscreenPromptArrow = true;

    /** Safe pixel margin from viewport edges before clamping to *Screen directional arrow state. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category = "Plum Pole|UI", meta = (AllowPrivateAccess = "true", ClampMin = "0"))
    float InteractPromptScreenMargin = 56.0f;

    // Legacy World-space prompt properties retained for BP_SoulThirdPerson serialization compatibility
    UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category = "Plum Pole|Legacy UI", meta = (AllowPrivateAccess = "true"))
    float InteractPromptHeightBelowCrown = 34.0f;

    UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category = "Plum Pole|Legacy UI", meta = (AllowPrivateAccess = "true", ClampMin = "0.05"))
    float InteractPromptBaseScale = 0.21f;

    // --- PBZ Exact Additive Camera Parameters (GA_StandingOnPole NBCamera) ---
    UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category = "Plum Pole|PBZ Camera", meta = (AllowPrivateAccess = "true"))
    bool bUsePlumPoleCameraBlend = true;

    /** PBZ StandingOnPoleDistance additive arm length (+300.0 cm). */
    UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category = "Plum Pole|PBZ Camera", meta = (AllowPrivateAccess = "true"))
    float PoleAdditiveArmLength = 300.0f;

    /** PBZ StandingOnPoleSocketOffset additive socket offset (0, +100, 0). */
    UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category = "Plum Pole|PBZ Camera", meta = (AllowPrivateAccess = "true"))
    FVector PoleAdditiveSocketOffset = FVector(0.0, 100.0, 0.0);

    /** PBZ finite camera additive blend duration (0.5 s). */
    UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category = "Plum Pole|PBZ Camera", meta = (AllowPrivateAccess = "true", ClampMin = "0.01"))
    float PoleCameraBlendDuration = 0.5f;

    // --- Legacy camera properties retained for BP_SoulThirdPerson serialization compatibility (not applied on poles) ---
    UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category = "Plum Pole|Legacy Camera", meta = (AllowPrivateAccess = "true", ClampMin = "100"))
    float GroundCameraArmLength = 340.0f;

    UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category = "Plum Pole|Legacy Camera", meta = (AllowPrivateAccess = "true"))
    FVector GroundCameraSocketOffset = FVector(0.0, 38.0, 44.0);

    UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category = "Plum Pole|Legacy Camera", meta = (AllowPrivateAccess = "true"))
    FVector GroundCameraTargetOffset = FVector(0.0, 0.0, 24.0);

    UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category = "Plum Pole|Legacy Camera", meta = (AllowPrivateAccess = "true", ClampMin = "40", ClampMax = "110"))
    float GroundCameraFOV = 68.0f;

    UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category = "Plum Pole|Legacy Camera", meta = (AllowPrivateAccess = "true", ClampMin = "150"))
    float PoleCameraArmLength = 640.0f;

    UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category = "Plum Pole|Legacy Camera", meta = (AllowPrivateAccess = "true"))
    FVector PoleCameraSocketOffset = FVector(0.0, 138.0, 44.0);

    UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category = "Plum Pole|Legacy Camera", meta = (AllowPrivateAccess = "true"))
    FVector PoleCameraTargetOffset = FVector(0.0, 0.0, 24.0);

    UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category = "Plum Pole|Legacy Camera", meta = (AllowPrivateAccess = "true", ClampMin = "40", ClampMax = "110"))
    float PoleCameraFOV = 68.0f;

    UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category = "Plum Pole|Legacy Camera", meta = (AllowPrivateAccess = "true", ClampMin = "0.5"))
    float CameraBlendSpeed = 4.5f;

    UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category = "Plum Pole|Legacy Camera", meta = (AllowPrivateAccess = "true", ClampMin = "-60", ClampMax = "20"))
    float InitialCameraPitch = -15.0f;

    UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category = "Plum Pole|Legacy Camera", meta = (AllowPrivateAccess = "true", ClampMin = "-25", ClampMax = "15"))
    float PoleCameraPitchOffset = 0.0f;

    // --- PBZ Timeline Animation Sequences ---
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Plum Pole|PBZ Animation", meta = (AllowPrivateAccess = "true"))
    TObjectPtr<UAnimSequence> DashSequence;

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Plum Pole|PBZ Animation", meta = (AllowPrivateAccess = "true"))
    TObjectPtr<UAnimSequence> JumpLSequence;

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Plum Pole|PBZ Animation", meta = (AllowPrivateAccess = "true"))
    TObjectPtr<UAnimSequence> JumpRSequence;

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Plum Pole|PBZ Animation", meta = (AllowPrivateAccess = "true"))
    TObjectPtr<UAnimSequence> IdleLSequence;

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Plum Pole|PBZ Animation", meta = (AllowPrivateAccess = "true"))
    TObjectPtr<UAnimSequence> IdleRSequence;

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Plum Pole|PBZ Animation", meta = (AllowPrivateAccess = "true"))
    TObjectPtr<UAnimSequence> JumpToPlatformLSequence;

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Plum Pole|PBZ Animation", meta = (AllowPrivateAccess = "true"))
    TObjectPtr<UAnimSequence> JumpToPlatformRSequence;

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Plum Pole|PBZ Animation", meta = (AllowPrivateAccess = "true"))
    TObjectPtr<UAnimSequence> JumpOffSequence;

    // --- Legacy animation properties retained for BP_SoulThirdPerson compatibility ---
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Plum Pole|Animation", meta = (AllowPrivateAccess = "true"))
    TObjectPtr<UAnimSequence> EnterPole;

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Plum Pole|Animation", meta = (AllowPrivateAccess = "true"))
    TObjectPtr<UAnimSequence> PerchRight;

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Plum Pole|Animation", meta = (AllowPrivateAccess = "true"))
    TObjectPtr<UAnimSequence> PerchLeft;

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Plum Pole|Animation", meta = (AllowPrivateAccess = "true"))
    TObjectPtr<UAnimSequence> HopFromRight;

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Plum Pole|Animation", meta = (AllowPrivateAccess = "true"))
    TObjectPtr<UAnimSequence> HopFromLeft;

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Plum Pole|Animation", meta = (AllowPrivateAccess = "true"))
    TObjectPtr<UAnimSequence> ChainHopFromRight;

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Plum Pole|Animation", meta = (AllowPrivateAccess = "true"))
    TObjectPtr<UAnimSequence> ChainHopFromLeft;

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Plum Pole|Animation", meta = (AllowPrivateAccess = "true"))
    TObjectPtr<UAnimSequence> ExitPole;

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Plum Pole|Animation", meta = (AllowPrivateAccess = "true"))
    TObjectPtr<UAnimSequence> ExitPoleLeft;

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Plum Pole|Animation", meta = (AllowPrivateAccess = "true"))
    TObjectPtr<UAnimSequence> ShortExitFromRight;

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Plum Pole|Animation", meta = (AllowPrivateAccess = "true"))
    TObjectPtr<UAnimSequence> ShortExitFromLeft;

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Plum Pole|Animation", meta = (AllowPrivateAccess = "true"))
    TObjectPtr<UMirrorDataTable> ExitMirrorTable;

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Plum Pole|Animation", meta = (AllowPrivateAccess = "true", ClampMin = "0", ClampMax = "1"))
    FVector2D EnterSection = FVector2D(0.0, 1.310 / 1.983333);

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Plum Pole|Animation", meta = (AllowPrivateAccess = "true"))
    bool bEnterLandsOnRightFoot = false;

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Plum Pole|Animation", meta = (AllowPrivateAccess = "true", ClampMin = "0", ClampMax = "1"))
    FVector2D HopSection = FVector2D(0.200 / 2.183333, 1.640 / 2.183333);

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Plum Pole|Animation", meta = (AllowPrivateAccess = "true", ClampMin = "0", ClampMax = "1"))
    FVector2D ChainHopSection = FVector2D(0.320 / 2.183333, 1.640 / 2.183333);

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Plum Pole|Animation", meta = (AllowPrivateAccess = "true", ClampMin = "0", ClampMax = "1"))
    FVector2D PoleFlipSection = FVector2D(0.0, 1.310 / 1.983333);

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Plum Pole|Animation", meta = (AllowPrivateAccess = "true", ClampMin = "0", ClampMax = "1"))
    FVector2D ExitSection = FVector2D(0.200 / 1.933333, 1.610 / 1.933333);

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Plum Pole|Animation", meta = (AllowPrivateAccess = "true", ClampMin = "0"))
    float PerchBlendTime = 0.50f;

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Plum Pole|Animation", meta = (AllowPrivateAccess = "true", ClampMin = "0"))
    float ChainHopSettleBlendTime = 0.50f;

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Plum Pole|Animation", meta = (AllowPrivateAccess = "true", ClampMin = "0"))
    float EntrySettleBlendTime = 0.50f;

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Plum Pole|Animation", meta = (AllowPrivateAccess = "true", ClampMin = "0"))
    float TraversalBlendTime = 0.15f;

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Plum Pole|Animation", meta = (AllowPrivateAccess = "true", ClampMin = "0"))
    float PoleFlipBlendTime = 0.25f;

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Plum Pole|Animation", meta = (AllowPrivateAccess = "true", ClampMin = "0"))
    float GroundBlendTime = 0.30f;

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Plum Pole|Animation", meta = (AllowPrivateAccess = "true", ClampMin = "0"))
    float PoleSoleHeight = 0.75f;

    UPROPERTY(Transient)
    TObjectPtr<USpringArmComponent> CachedCameraBoom;

    UPROPERTY(Transient)
    TObjectPtr<UCameraComponent> CachedFollowCamera;

    // Finite-duration 0.5 s PBZ additive camera state (bound to the specific SpringArm that received the additive offset)
    TWeakObjectPtr<USpringArmComponent> AppliedCameraSpringArm;
    float AppliedAdditiveArmLength = 0.0f;
    FVector AppliedAdditiveSocketOffset = FVector::ZeroVector;
    float CameraBlendStartArm = 0.0f;
    float CameraBlendTargetArm = 0.0f;
    FVector CameraBlendStartSocket = FVector::ZeroVector;
    FVector CameraBlendTargetSocket = FVector::ZeroVector;
    float CameraBlendElapsed = 0.0f;
    bool bCameraBlending = false;

    TWeakObjectPtr<APlumPoleActor> PromptTargetPole;
    EPlumPoleInteractUIState CurrentPromptUIState = EPlumPoleInteractUIState::None;
    FVector LastPromptDisplayWorldLocation = FVector::ZeroVector;
    FVector2D LastValidScreenEdgeDir = FVector2D(0.0, 1.0);
    bool bLastPromptWasScreenEdge = false;
    float PromptAlpha = 0.0f;
    bool bUsingGamepad = false;
    bool bInteractPromptInCombat = false;
    EPlumPoleGamepadIconStyle InteractPromptGamepadStyle = EPlumPoleGamepadIconStyle::Xbox;

    // Blueprint orchestration diagnostics
    int32 BlueprintPlumPoleTickCount = 0;
    int32 TimelineSwitchEventCount = 0;
};
