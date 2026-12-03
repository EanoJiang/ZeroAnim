#pragma once

#include "SoulZiplineAssets.h"

namespace SoulZipline
{
struct FChooserScenario
{
    EZiplineQueryPhase Phase;
    float Yaw;
    const TCHAR* Expected;

    FZiplineChooserContext Context() const { return {Phase, Yaw}; }
};

inline constexpr FChooserScenario ChooserScenarios[] = {
    {EZiplineQueryPhase::Entry, -180.f, TEXT("TurnLeft")},
    {EZiplineQueryPhase::Entry, -90.f, TEXT("TurnLeft")},
    {EZiplineQueryPhase::Entry, -45.f, TEXT("TurnLeft")},
    {EZiplineQueryPhase::Entry, -44.99f, TEXT("Mount")},
    {EZiplineQueryPhase::Entry, 0.f, TEXT("Mount")},
    {EZiplineQueryPhase::Entry, 44.99f, TEXT("Mount")},
    {EZiplineQueryPhase::Entry, 45.f, TEXT("TurnRight")},
    {EZiplineQueryPhase::Entry, 90.f, TEXT("TurnRight")},
    {EZiplineQueryPhase::Entry, 180.f, TEXT("TurnRight")},
    {EZiplineQueryPhase::Mount, 0.f, TEXT("Mount")},
    {EZiplineQueryPhase::Ride, 0.f, TEXT("Ride")},
    {EZiplineQueryPhase::Dismount, 0.f, TEXT("Dismount")}
};
}
