#pragma once

#include "Gamemodes/Race/Race.h"

#include <chrono>
#include <functional>
#include <string>

namespace Mode_Race
{
    enum class ESmartPickMode : int
    {
        InGroupPreferred = 0,
        OutsideGroupEscape,
        RandomWeighted,
        DramaSpotlight
    };

    enum class ESmartSwitchTier : int
    {
        None = 0,
        Tier1_StallOrClimax,
        Tier2_EventSpotlight,
        Tier3_Opportunistic
    };

    struct SmartMarblePick
    {
        SDK::AMarble* Marble = nullptr;
        std::string Name;
        int Rank = 0;
        float Weight = 0.0f;
        float TrackDistanceLeftMeters = -1.0f;
        bool bSightlineClear = true;
        std::string ReasonSummary;
    };

    struct SmartSwitchDecision
    {
        bool bShouldSwitch = false;
        ESmartSwitchTier Tier = ESmartSwitchTier::None;
        SmartMarblePick Pick;
        std::string ReasonTag;
    };

    struct SmartSelectorContext
    {
        const InternalPlacementSnapshot* Placement = nullptr;
        SDK::AMarble* CurrentMarble = nullptr;
        std::string CurrentMarbleName;
        SDK::AMarble* ExcludeMarble = nullptr;
        int CurrentRank = 0;
        int GroupMinRank = 0;
        int GroupMaxRank = 0;
        int NearMaxDelta = 50;
        int FinishedCount = 0;
        float ElapsedRaceSec = 0.0f;
        float CurrentDwellSec = 0.0f;
        bool bCooldownReady = true;
        bool bTransitionLockClear = true;
        std::chrono::steady_clock::time_point Now{};
        std::function<bool(SDK::AMarble*)> IsMarbleValidForPick;
        std::function<bool(SDK::AMarble*)> IsSightlineClear;
    };

    bool IsSmartCameraSwitchingEnabled();
    void ResetSmartCameraSelector();

    void UpdateSmartCameraHistory(
        const InternalPlacementSnapshot& snapshot,
        SDK::AMarble* viewedMarble,
        const std::string& viewedName,
        float dtSec,
        const std::chrono::steady_clock::time_point& now);

    bool SelectSmartWeightedMarble(
        const SmartSelectorContext& ctx,
        ESmartPickMode mode,
        SmartMarblePick& outPick,
        bool bRequireSafeRunwayOnly = false);

    SmartSwitchDecision EvaluateSmartProactiveSwitch(const SmartSelectorContext& ctx);
}
