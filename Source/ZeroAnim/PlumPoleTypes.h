#pragma once

#include "AlphaBlend.h"
#include "CoreMinimal.h"
#include "PlumPoleTypes.generated.h"

class APlumPoleActor;
class UAnimSequence;
class UMirrorDataTable;

/** 跳桩状态机高层状态 */
UENUM(BlueprintType)
enum class EPlumPoleTraversalState : uint8
{
    Grounded    UMETA(DisplayName = "地面"),
    Entering    UMETA(DisplayName = "上桩中"),
    Perched     UMETA(DisplayName = "桩上待机"),
    Hopping     UMETA(DisplayName = "桩间跳跃"),
    Dismounting UMETA(DisplayName = "下桩中")
};

/** 历史时间映射曲线类型（保留以兼容旧蓝图资产） */
UENUM(BlueprintType)
enum class EPlumPoleTimeCurve : uint8
{
    Linear,
    NearHop,
    ForwardFlip,
    JumpOff
};

/** 原版 PBZ GA_StandingOnPole 8 条探索向时间轴枚举 */
UENUM(BlueprintType)
enum class EPlumPoleTimeline : uint8
{
    None             UMETA(DisplayName = "无"),
    Dash             UMETA(DisplayName = "远跨翻跃 (Dash)"),
    Jump_L           UMETA(DisplayName = "左脚近跳 (Jump_L)"),
    Jump_R           UMETA(DisplayName = "右脚近跳 (Jump_R)"),
    Idle_L           UMETA(DisplayName = "左脚站桩待机 (Idle_L)"),
    Idle_R           UMETA(DisplayName = "右脚站桩待机 (Idle_R)"),
    JumpToPlatform_L UMETA(DisplayName = "左脚下桩到平台 (JumpToPlatform_L)"),
    JumpToPlatform_R UMETA(DisplayName = "右脚下桩到平台 (JumpToPlatform_R)"),
    JumpOff          UMETA(DisplayName = "主动后翻跳下 (JumpOff)")
};

/** 原版 PBZ CharacterState.Action.Phase.* 动作阶段枚举 */
UENUM(BlueprintType)
enum class EPlumPoleActionPhase : uint8
{
    None   UMETA(DisplayName = "无阶段"),
    Act    UMETA(DisplayName = "执行期 (Act/可预输入缓冲)"),
    Combo  UMETA(DisplayName = "连跳窗口 (Combo)"),
    Cancel UMETA(DisplayName = "取消窗口 (Cancel)")
};

/** 历史输入响应枚举（保留以兼容旧蓝图资产） */
UENUM(BlueprintType)
enum class EPlumPoleInputResponse : uint8
{
    Ignore,
    Consume,
    Enter,
    HopOrDismount,
    PoleFlip,
    BufferRequest,
    ChainFromGround
};

/** 原版 PBZ W_InteractionUI 5 状态交互提示枚举 */
UENUM(BlueprintType)
enum class EPlumPoleInteractUIState : uint8
{
    None              UMETA(DisplayName = "隐藏"),
    Virtual           UMETA(DisplayName = "外圈感知环 (Virtual)"),
    VirtualScreen     UMETA(DisplayName = "离屏感知箭头 (VirtualScreen)"),
    InputAction       UMETA(DisplayName = "可交互按键 (InputAction)"),
    InputActionScreen UMETA(DisplayName = "离屏按键箭头 (InputActionScreen)")
};

/** 手柄按键图标风格（Xbox A vs PlayStation Cross） */
UENUM(BlueprintType)
enum class EPlumPoleGamepadIconStyle : uint8
{
    Xbox,
    PlayStation
};

/** 历史阶段进度结构体（保留以兼容 BP_SoulThirdPerson 序列化字段） */
USTRUCT(BlueprintType)
struct ZEROANIM_API FPlumPoleTraversalTiming
{
    GENERATED_BODY()

    FPlumPoleTraversalTiming() = default;
    FPlumPoleTraversalTiming(float Takeoff, float Contact, float Chain)
        : TakeoffProgress(Takeoff), ContactProgress(Contact), ChainProgress(Chain)
    {
    }

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Timing", meta = (ClampMin = "0", ClampMax = "1"))
    float TakeoffProgress = 0.0f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Timing", meta = (ClampMin = "0", ClampMax = "1"))
    float ContactProgress = 1.0f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Timing", meta = (ClampMin = "0", ClampMax = "1"))
    float ChainProgress = 1.0f;
};

/** 跳桩动画播放配置结构体（Sequence 为空表示淡出回到地面 Locomotion） */
USTRUCT(BlueprintType)
struct ZEROANIM_API FPlumPolePlayback
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Animation")
    TObjectPtr<UAnimSequence> Sequence;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Animation")
    bool bLoop = false;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Animation", meta = (ClampMin = "0"))
    float BlendTime = 0.0f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Animation")
    FVector2D Section = FVector2D(0.0, 1.0);

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Animation")
    TObjectPtr<UMirrorDataTable> MirrorTable;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Animation")
    EAlphaBlendOption BlendOption = EAlphaBlendOption::HermiteCubic;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Animation")
    EPlumPoleTimeCurve TimeCurve = EPlumPoleTimeCurve::Linear;
};

/** 时间轴切换上下文结构体（用于在 C++ 与蓝图节点间传递完整切换参数） */
USTRUCT(BlueprintType)
struct ZEROANIM_API FPlumPoleTimelineContext
{
    GENERATED_BODY()

    UPROPERTY(BlueprintReadWrite, Category = "PlumPole|Timeline")
    EPlumPoleTimeline PreviousTimeline = EPlumPoleTimeline::None;

    UPROPERTY(BlueprintReadWrite, Category = "PlumPole|Timeline")
    EPlumPoleTimeline NewTimeline = EPlumPoleTimeline::None;

    UPROPERTY(BlueprintReadWrite, Category = "PlumPole|Timeline")
    float StartTimeSeconds = 0.0f;

    UPROPERTY(BlueprintReadWrite, Category = "PlumPole|Timeline")
    float PreviousAnimTimeSeconds = 0.0f;

    UPROPERTY(BlueprintReadWrite, Category = "PlumPole|Timeline")
    float OutgoingRate = 1.0f;

    UPROPERTY(BlueprintReadWrite, Category = "PlumPole|Timeline")
    bool bNaturalAutoBlendOut = false;
};

/** 桩顶交互提示查询结果结构体（用于 C++ 检测节点与蓝图/应用节点解耦协作） */
USTRUCT(BlueprintType)
struct ZEROANIM_API FPlumPolePromptQueryResult
{
    GENERATED_BODY()

    UPROPERTY(BlueprintReadWrite, Category = "PlumPole|UI")
    TObjectPtr<APlumPoleActor> TargetPole;

    UPROPERTY(BlueprintReadWrite, Category = "PlumPole|UI")
    EPlumPoleInteractUIState DesiredUIState = EPlumPoleInteractUIState::None;

    UPROPERTY(BlueprintReadWrite, Category = "PlumPole|UI")
    FVector DisplayWorldLocation = FVector::ZeroVector;

    UPROPERTY(BlueprintReadWrite, Category = "PlumPole|UI")
    bool bUseScreenEdge = false;

    UPROPERTY(BlueprintReadWrite, Category = "PlumPole|UI")
    float ScreenAngleDegrees = 0.0f;
};
