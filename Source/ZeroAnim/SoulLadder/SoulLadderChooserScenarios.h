#pragma once

#include "SoulLadderAssets.h"

// Independent probes used by the migration self-check and the post-save automation test.
namespace SoulLadder
{
struct FChooserScenario
{
    ELadderQueryPhase Phase;
    bool Down, Alternate;
    float X, Y, Speed;
    const TCHAR* Expected;

    FLadderChooserContext Context() const
    {
        return {Phase, Down, Alternate, X, Y, Speed};
    }
};

inline constexpr FChooserScenario ChooserScenarios[] = {
    {ELadderQueryPhase::Entry, true, true,  0, 0, 0, TEXT("Start_Top_02")},
    {ELadderQueryPhase::Entry, true, false, 0, 0, 0, TEXT("Start_Top")},
    {ELadderQueryPhase::Entry, false, false, 0, 0, 200, TEXT("Start_BottomFront")},
    {ELadderQueryPhase::Entry, false, true, 80.01f, 0, 0, TEXT("Start_BottomBack_Left_Run")},
    {ELadderQueryPhase::Entry, false, false, 45, 1, 160.01f, TEXT("Start_BottomBack_Left_Run")},
    {ELadderQueryPhase::Entry, false, false, 80, 0, 160, TEXT("Start_BottomBack_Left")},
    {ELadderQueryPhase::Entry, false, false, 81, -1, 0, TEXT("Start_BottomBack_Right_Run")},
    {ELadderQueryPhase::Entry, false, false, 45, -1, 161, TEXT("Start_BottomBack_Right_Run")},
    {ELadderQueryPhase::Entry, false, true, 45, -1, 0, TEXT("Start_BottomBack_Right")},
    {ELadderQueryPhase::Loop, false, false, 0, 0, 0, TEXT("Loop_Up_1")},
    {ELadderQueryPhase::Loop, true, true, 0, 0, 0, TEXT("Loop_Down_1")},
    {ELadderQueryPhase::Exit, false, true, 0, 0, 0, TEXT("End_Up_1")},
    {ELadderQueryPhase::Exit, true, false, 0, 0, 0, TEXT("End_Down_1")}
};
}
