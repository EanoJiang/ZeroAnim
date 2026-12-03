#pragma once
#include "CoreMinimal.h"

struct FLadderGripShape
{
    FQuat Rotation;     // Wrist axes in ladder space for the closed-finger pose.
    FVector Wrist;      // Wrist position relative to the center of a rung (cm).
};

namespace SoulLadderGrip
{
    // LOD0 skin of the two visible bodies, fingers taken from Hun_Ladder_Up_L at time zero.
    inline FLadderGripShape Shape(bool YuYao,int Side,bool Cap=false)
    {
        if(YuYao)
        {
            if(Side==0)return {FQuat(0.6807868,-0.0478386,0.1241009,0.7203053).GetNormalized(),Cap?FVector(-11.6952466,0.0000000,5.6760900):FVector(-11.7031549,0.0000000,5.6545823)};
            return {FQuat(0.1717353,0.6980724,-0.6950886,-0.0073316).GetNormalized(),Cap?FVector(-11.5667506,0.0000000,5.4038940):FVector(-11.5089164,0.0000000,5.3957377)};
        }
        if(Side==0)return {FQuat(0.6929886,0.0428861,0.1711970,0.6990130).GetNormalized(),Cap?FVector(-9.7884177,0.0000000,3.7019134):FVector(-9.7804374,0.0000000,3.7518738)};
        return {FQuat(0.1838290,0.7076245,-0.6821567,-0.0116931).GetNormalized(),Cap?FVector(-10.1685959,0.0000000,3.4246809):FVector(-10.1691479,0.0000000,3.4059284)};
    }

    inline double SlideHeight(bool YuYao,int Side)
    {
        // Keep the two catches half a rung apart, at heights where the forearm
        // can meet the palm without folding the wrist on the lower catch.
        return YuYao ? (Side==0 ? 49. : 74.) : (Side==0 ? 34. : 59.);
    }
    // Cross-sections through the actual wood_3 and wood_1 meshes, after the placed 90° yaw.
    inline FVector Center(int Side,bool Cap)
    {
        if(Side==0)return Cap?FVector(-5.885,-20,5.16):FVector(-5.89,-20,5.18);
        return Cap?FVector(-5.905,20,5.02):FVector(-5.895,20,5.035);
    }
}




