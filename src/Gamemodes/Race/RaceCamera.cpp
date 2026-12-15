#include "Gamemodes/Race/RaceInternal.h"
#include "Gamemodes/Race/RaceCameraSelector.h"
#include "Core/GameThreadHook.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <random>
#include <unordered_set>

namespace Mode_Race
{
    using namespace Internal;

    bool SetFocusCameraDistance(float distance, std::string* outFocusedMarbleName)
    {
        if (outFocusedMarbleName)
            outFocusedMarbleName->clear();

        if (!std::isfinite(distance) || distance <= 0.0f)
            return false;

        bool bUpdated = false;
        SDK::APlayerController* playerController = GetLocalPlayerController();
        SDK::APlayerCameraManager* cameraManager = nullptr;

        if (playerController &&
            MemoryHelpers::IsValidLiveUObject(playerController->PlayerCameraManager))
        {
            cameraManager = playerController->PlayerCameraManager;
        }
        else if (SDK::UObject::GObjects)
        {
            SDK::UClass* camMgrClass = SDK::APlayerCameraManager::StaticClass();
            if (camMgrClass)
            {
                const int initialCount = SDK::UObject::GObjects->Num();
                for (int i = initialCount - 1; i >= 0; --i)
                {
                    if (i >= SDK::UObject::GObjects->Num())
                        break;

                    SDK::UObject* Obj = SDK::UObject::GObjects->GetByIndex(i);
                    if (!MemoryHelpers::IsValidLiveUObject(Obj))
                        continue;

                    if (Obj->IsA(camMgrClass))
                    {
                        cameraManager = static_cast<SDK::APlayerCameraManager*>(Obj);
                        break;
                    }
                }
            }
        }

        if (MemoryHelpers::IsValidLiveUObject(cameraManager))
        {
            cameraManager->FreeCamDistance = distance;
            bUpdated = true;

            if (!playerController && MemoryHelpers::IsValidLiveUObject(cameraManager->PCOwner))
            {
                playerController = cameraManager->PCOwner;
            }
        }

        if (MemoryHelpers::IsValidLiveUObject(playerController))
        {
            SDK::AActor* viewTarget = playerController->GetViewTarget();
            if (MemoryHelpers::IsValidLiveUObject(viewTarget))
            {
                SDK::UClass* marbleClass = SDK::AMarble::StaticClass();
                SDK::UClass* followCamClass = SDK::AFollowCamera::StaticClass();
                if (marbleClass && viewTarget->IsA(marbleClass))
                {
                    auto* marble = static_cast<SDK::AMarble*>(viewTarget);
                    if (marble->_MinTargetArmLength > 0.0f && distance < marble->_MinTargetArmLength)
                    {
                        marble->_MinTargetArmLength = distance;
                    }
                    if (marble->_MaxTargetArmLength > 0.0f && distance > marble->_MaxTargetArmLength)
                    {
                        marble->_MaxTargetArmLength = distance;
                    }
                    marble->_InitialCameraBoomLength = distance;

                    // AMarble stores its unreflected desired arm target at 0x0594
                    // (between _TargetArmLengthZoomSpeed and _TargetArmLengthLerpSpeed)
                    // and FInterpTo's _CameraBoom->TargetArmLength toward it on tick.
                    constexpr uintptr_t kMarbleDesiredArmLengthOffset = 0x0594;
                    const uintptr_t desiredArmLengthAddr = reinterpret_cast<uintptr_t>(marble) + kMarbleDesiredArmLengthOffset;
                    int32_t rawTargetInt = 0;
                    float currentDesiredArmLength = 0.0f;
                    if (MemoryHelpers::SafeRead4Bytes(desiredArmLengthAddr, &rawTargetInt, &currentDesiredArmLength) &&
                        std::isfinite(currentDesiredArmLength) &&
                        currentDesiredArmLength >= 10.0f &&
                        currentDesiredArmLength <= 25000.0f)
                    {
                        MemoryHelpers::SafeWriteFloat(desiredArmLengthAddr, distance);
                    }

                    if (MemoryHelpers::IsValidLiveUObject(marble->_CameraBoom))
                    {
                        marble->_CameraBoom->TargetArmLength = distance;
                        bUpdated = true;
                    }
                    if (outFocusedMarbleName)
                    {
                        *outFocusedMarbleName = ExtractMarbleNameUtf8(marble);
                    }
                }
                else if (followCamClass && viewTarget->IsA(followCamClass))
                {
                    auto* followCam = static_cast<SDK::AFollowCamera*>(viewTarget);
                    if (MemoryHelpers::IsValidLiveUObject(followCam->CameraBoom))
                    {
                        followCam->CameraBoom->TargetArmLength = distance;
                        bUpdated = true;
                    }
                }
            }
        }

        return bUpdated;
    }

    namespace
    {
        enum class ECinematicDirectorStyle : int
        {
            WideBroadcast = 0,
            HighCrane,
            SkylineAerial,
            TopDownOverview,
            HeroLowChase,
            CornerSweep,
            DropDive,
            DuelTight,
            PackHeli,
            FinalSprint,
            ClearanceRecovery
        };

        const char* DirectorStyleToString(ECinematicDirectorStyle style)
        {
            switch (style)
            {
            case ECinematicDirectorStyle::WideBroadcast: return "WideBroadcast";
            case ECinematicDirectorStyle::HighCrane: return "HighCrane";
            case ECinematicDirectorStyle::SkylineAerial: return "SkylineAerial";
            case ECinematicDirectorStyle::TopDownOverview: return "TopDownOverview";
            case ECinematicDirectorStyle::HeroLowChase: return "HeroLowChase";
            case ECinematicDirectorStyle::CornerSweep: return "CornerSweep";
            case ECinematicDirectorStyle::DropDive: return "DropDive";
            case ECinematicDirectorStyle::DuelTight: return "DuelTight";
            case ECinematicDirectorStyle::PackHeli: return "PackHeli";
            case ECinematicDirectorStyle::FinalSprint: return "FinalSprint";
            case ECinematicDirectorStyle::ClearanceRecovery: return "ClearanceRecovery";
            default: return "Unknown";
            }
        }

        enum class ETrackObstacleKind : int
        {
            None = 0,
            FunnelHopper,
            Plinko,
            TunnelInterior,
            TunnelExit,
            DynamicOrbit,
            BlockedSpring
        };

        const char* TrackObstacleKindToString(ETrackObstacleKind kind)
        {
            switch (kind)
            {
            case ETrackObstacleKind::None: return "None";
            case ETrackObstacleKind::FunnelHopper: return "FunnelHopper";
            case ETrackObstacleKind::Plinko: return "Plinko";
            case ETrackObstacleKind::TunnelInterior: return "TunnelInterior";
            case ETrackObstacleKind::TunnelExit: return "TunnelExit";
            case ETrackObstacleKind::DynamicOrbit: return "DynamicOrbit";
            case ETrackObstacleKind::BlockedSpring: return "BlockedSpring";
            default: return "Unknown";
            }
        }

        struct LocalObstacleInfo
        {
            ETrackObstacleKind kind = ETrackObstacleKind::None;
            bool bHasOpaqueCeiling = false;
            float ceilingDist = 9999.0f;
            int opaqueSideHits = 0;
            SDK::FVector focusCenter{ 0.0, 0.0, 0.0 };
            SDK::FVector packOffset{ 0.0, 0.0, 0.0 };
            SDK::FVector openFaceDir{ 0.0, 0.0, 0.0 };
            bool bHasOpenFaceDir = false;
            SDK::FVector tunnelExitPos{ 0.0, 0.0, 0.0 };
            bool bHasTunnelExit = false;
            std::string debugTag;
        };

        struct DirectorSceneMetrics
        {
            int aliveCount = 0;
            float leaderSpeedMps = 0.0f;
            float packAvgSpeedMps = 0.0f;
            float minVelZ = 0.0f;
            float leaderYawRateDegPerSec = 0.0f;
            float leadGapMeters = -1.0f;
            float packSpreadMeters = -1.0f;
            float leaderDistToFinishMeters = -1.0f;
            bool bIsDropping = false;
            bool bIsTurningHard = false;
            bool bIsCloseBattle = false;
            bool bIsDensePack = false;
            bool bIsHighSpeed = false;
            bool bIsFinalStretch = false;
        };

        struct CinematicCameraState
        {
            bool bActive = false;
            bool bUsingNativeDirector = false;
            bool bDirectorRecoveryToChase = false;
            bool bSuppressPlayerCard = false;
            bool bAppliedCinePreset = false;
            std::chrono::steady_clock::time_point lastTickTime{};
            std::chrono::steady_clock::time_point lastReacquireAttempt{};
            std::chrono::steady_clock::time_point lastDebugLogTime{};
            std::chrono::steady_clock::time_point lastOcclusionCheckTime{};
            std::chrono::steady_clock::time_point occlusionHoldUntil{};
            std::chrono::steady_clock::time_point chaseBlockedSince{};
            std::chrono::steady_clock::time_point chaseClearSince{};
            std::chrono::steady_clock::time_point lastOcclusionLogTime{};
            std::chrono::steady_clock::time_point blendFinishTime{};
            std::chrono::steady_clock::time_point directorWatchdogLastCheck{};
            std::chrono::steady_clock::time_point directorBlockedSince{};
            std::chrono::steady_clock::time_point directorClearSince{};
            std::chrono::steady_clock::time_point directorLastReplanTime{};
            std::chrono::steady_clock::time_point directorFinishShotSince{};
            std::chrono::steady_clock::time_point directorRecoveryResumeAt{};
            std::chrono::steady_clock::time_point directorStyleChangedAt{};
            std::chrono::steady_clock::time_point directorLastStyleEval{};
            std::chrono::steady_clock::time_point directorLastLeaderYawTime{};
            std::chrono::steady_clock::time_point directorLastObstacleEval{};
            std::chrono::steady_clock::time_point directorSpringEnteredAt{};
            std::chrono::steady_clock::time_point directorSpringClearSince{};
            std::chrono::steady_clock::time_point springLastStepTime{};
            std::chrono::steady_clock::time_point springLastExitTime{};
            std::chrono::steady_clock::time_point springLastBlockedSearchTime{};
            std::chrono::steady_clock::time_point lastPlayerSwitchTime{};
            std::chrono::steady_clock::time_point playerSwitchCooldownUntil{};
            std::chrono::steady_clock::time_point cameraTransitionFinishTime{};
            std::chrono::steady_clock::time_point lastPassiveDirectorSwitchLogTime{};
            int64_t lastPlayerSwitchCooldownMs = 0;
            int currentPlacementRank = 0;
            int groupMinRank = 0;
            int groupMaxRank = 0;
            int consecutiveFollowedDeaths = 0;
            std::string lastCountedDeadMarbleName;
            const SDK::AMarble* lastCountedDeadMarblePtr = nullptr;
            CachedUObject<SDK::AMarble> lastTrackedDirectorMarble;
            std::string lastTrackedDirectorMarbleName;
            float lastTrackedDirectorMarbleLastTrackLeftM = -1.0f;
            CachedUObject<SDK::AMarble> lastObservedDirectorMarble;
            float followedMarbleLastTrackLeftM = -1.0f;
            int lastObservedFinishedCount = 0;
            std::chrono::steady_clock::time_point directorShotChangeWindowStart{};
            int directorShotChangesInWindow = 0;
            std::chrono::steady_clock::time_point lastFinishChurnEscapeTime{};
            std::string lastSmartPickSummary;
            std::chrono::steady_clock::time_point lastSmartEvalTime{};
            std::chrono::steady_clock::time_point lastSmartHistoryTime{};
            std::chrono::steady_clock::time_point currentMarbleDwellStart{};
            std::chrono::steady_clock::time_point cameraCollisionSince{};
            std::chrono::steady_clock::time_point cameraCollisionClearSince{};
            std::chrono::steady_clock::time_point lastCollisionRecoveryTime{};
            float elapsedSec = 0.0f;
            float currentYaw = -113.0f;
            float currentPitch = -26.0f;
            float currentDistance = 1550.0f;
            float currentBoomLagSpeed = 6.5f;
            float currentBoomRotLagSpeed = 5.0f;
            int lastLoggedShot = -1;
            int reacquireFailures = 0;
            int collisionRecoveryStreak = 0;
            int prevDirectorTelemetryCollisionFrames = 0;
            bool bHasPrevDirectorTelemetry = false;
            std::string lastCollisionHitName;
            std::string lastLoggedViewedPlayer;
            std::string pendingViewedPlayer;
            int pendingViewedPlayerStreak = 0;

            ECinematicDirectorStyle activeDirectorStyle = ECinematicDirectorStyle::HighCrane;
            ECinematicDirectorStyle prevDirectorStyle = ECinematicDirectorStyle::WideBroadcast;
            ECinematicDirectorStyle appliedDirectorStyle = ECinematicDirectorStyle::HighCrane;
            bool bDirectorInBlockedRecovery = false;
            int directorBlockedReplanCount = 0;
            bool bHasPrevLeaderMoveYaw = false;
            double prevLeaderMoveYawDeg = 0.0;
            float smoothedLeaderYawRate = 0.0f;

            // Dynamic spring camera override (keeps viewTarget on ARaceAutoCameraDirector -> zero viewer card popup, zero collision snagging)
            bool bDirectorSpringActive = false;
            bool bFastCameraCallbackRegistered = false;
            ETrackObstacleKind activeObstacleKind = ETrackObstacleKind::None;
            ETrackObstacleKind pendingObstacleKind = ETrackObstacleKind::None;
            ETrackObstacleKind lastExitedObstacleKind = ETrackObstacleKind::None;
            int pendingObstacleStreak = 0;
            CachedUObject<SDK::AMarble> springTargetMarble;
            float springCustomDistMult = 1.0f;
            SDK::FVector springPos{ 0.0, 0.0, 0.0 };
            SDK::FVector springVel{ 0.0, 0.0, 0.0 };
            SDK::FVector springTargetPos{ 0.0, 0.0, 0.0 };
            SDK::FVector springLookTarget{ 0.0, 0.0, 0.0 };
            SDK::FVector springSmoothedLookTarget{ 0.0, 0.0, 0.0 };
            SDK::FVector springPackOffset{ 0.0, 0.0, 0.0 };
            SDK::FVector springPackOffsetTarget{ 0.0, 0.0, 0.0 };
            double springSmoothedFwdX = 1.0;
            double springSmoothedFwdY = 0.0;
            bool bHasSpringSmoothedFwd = false;
            double springYaw = 0.0;
            double springYawVel = 0.0;
            double springPitch = -35.0;
            double springPitchVel = 0.0;
            double springFov = 74.0;
            double springFovVel = 0.0;
            double springTargetFov = 74.0;
            float springOrbitYawDeg = 0.0f;
            float springOrbitDirection = 1.0f;
            float springOrbitSpeedDegPerSec = 22.0f;
            float springOrbitPhaseSec = 0.0f;
            float springOrbitPitchTarget = -44.0f;
            float springOrbitPitchCurrent = -44.0f;
            int directorStyleSwitchesSinceOrbit = 0;
            int directorSeedCycle = 0;
            float springDynamicArmScale = 1.0f;
            float springTargetArmScale = 1.0f;
            float springPlinkoLockedYawDeg = 0.0f;
            bool bHasPlinkoLockedYaw = false;
            SDK::FVector springTunnelExitPos{ 0.0, 0.0, 0.0 };
            bool bHasSpringTunnelExit = false;
            float springBlockedTargetYaw = 0.0f;
            float springBlockedTargetPitch = -48.0f;
            float springBlockedTargetScale = 1.0f;
            bool bHasSpringBlockedTarget = false;
            LocalObstacleInfo lastObstacleInfo{};

            bool bOcclusionOverrideActive = false;
            float occlusionTargetYaw = -113.0f;
            float occlusionTargetPitch = -32.0f;
            float occlusionDistanceScale = 1.0f;

            CachedUObject<SDK::AMarble> followedMarble;
            std::string followedMarbleName;
            CachedUObject<SDK::AMarble> blendingFromMarble;

            CachedUObject<SDK::AMarble> trackedVelocityMarble;
            bool bHasPrevMarbleLoc = false;
            SDK::FVector prevMarbleLoc{ 0.0, 0.0, 0.0 };

            CachedUObject<SDK::AMarble> lastBoomMarble;
            bool bSavedBoom = false;
            bool bOrigDoCollisionTest = true;
            bool bOrigUsePawnControlRotation = false;
            bool bOrigInheritPitch = false;
            bool bOrigInheritYaw = false;
            bool bOrigInheritRoll = false;
            bool bOrigAbsoluteRotation = false;
            bool bOrigEnableCameraLag = false;
            bool bOrigEnableCameraRotationLag = false;
            bool bOrigUseCameraLagSubstepping = false;
            float origCameraLagSpeed = 10.0f;
            float origCameraRotationLagSpeed = 10.0f;
            SDK::FVector origSocketOffset{ 0.0, 0.0, 0.0 };
            SDK::FVector origTargetOffset{ 0.0, 0.0, 0.0 };
            SDK::FRotator origSpringArmRotation{ 0.0, 0.0, 0.0 };

            CachedUObject<SDK::ARaceAutoCameraDirector> lastDirector;
            bool bSavedDirectorSettings = false;
            SDK::FRaceAutoCameraDirectorSettings origDirectorSettings{};
            float appliedDirectorDistMult = -1.0f;

            SDK::UWorld* collisionClearedWorld = nullptr;
            std::unordered_set<uintptr_t> collisionClearedPrimitives;
            std::chrono::steady_clock::time_point lastWorldCollisionSweepTime{};
        };

        CinematicCameraState g_CineCam;

        constexpr SDK::ECollisionChannel kCameraNoCollisionChannel = SDK::ECollisionChannel::ECC_GameTraceChannel50;

        constexpr double kCameraSocketOffsetZ = 85.0;
        constexpr double kCameraTargetOffsetZ = 30.0;
        constexpr float kBaseDirectorDistanceScale = 1.40f;
        constexpr float kDefaultChaseMinDistance = 1350.0f;
        constexpr float kDefaultChaseSpeedBonus = 750.0f;
        constexpr int64_t kDirectorBlockedReplanMs = 750;
        constexpr int64_t kDirectorBlockedSeedRecoveryMs = 1750;
        constexpr int64_t kDirectorReplanCooldownMs = 950;
        constexpr int64_t kDirectorEnclosedReplanCooldownMs = 3000;
        constexpr int kMinPlacementRank = 1;
        constexpr int kMaxPlacementRank = 1000;
        constexpr int kDefaultPlacementGroupSize = 100;
        constexpr int kDefaultSwitchNearMaxDelta = 50;
        constexpr int kConsecutiveDeathsForceOutOfGroup = 5;
        constexpr int64_t kDefaultSwitchNearCooldownMs = 2500;
        constexpr int64_t kDefaultSwitchGroupCooldownMs = 3500;
        constexpr int64_t kDefaultSwitchOutsideGroupCooldownMs = 7000;
        constexpr int64_t kDefaultSwitchTransitionOverheadMs = 600;
        constexpr int64_t kDefaultCameraCollisionRecoveryMs = 800;
        constexpr int64_t kCameraCollisionClearGraceMs = 300;
        constexpr int64_t kCameraCollisionRecoveryCooldownMs = 1200;
        constexpr float kMinSafeFinishRunwayMeters = 120.0f;
        constexpr float kMinSafeFinishEtaSeconds = 4.5f;
        constexpr float kRelaxedFinishRunwayMeters = 60.0f;
        constexpr float kRelaxedFinishEtaSeconds = 2.5f;
        constexpr float kImminentFinishMeters = 60.0f;
        constexpr float kImminentFinishEtaSeconds = 2.5f;

        struct SwitchCooldownInfo
        {
            int PrevRank = 0;
            int NewRank = 0;
            int Delta = 0;
            int GroupMin = 0;
            int GroupMax = 0;
            int64_t CooldownMs = 0;
            const char* TierLabel = "";
        };

        int GetCameraPlacementGroupSize()
        {
            const int cfgSize = GetConfigInt("CameraPlacementGroupSize", kDefaultPlacementGroupSize);
            return std::clamp(cfgSize, 2, kMaxPlacementRank);
        }

        int GetCameraSwitchNearMaxDelta(int groupSize)
        {
            const int groupRadius = (std::max)(1, groupSize - 1);
            const int cfgNear = GetConfigInt("CameraSwitchNearMaxDelta", kDefaultSwitchNearMaxDelta);
            return std::clamp(cfgNear, 1, groupRadius);
        }

        int64_t GetCameraSwitchNearCooldownMs()
        {
            const int cfgMs = GetConfigInt("CameraSwitchNearCooldownMs", static_cast<int>(kDefaultSwitchNearCooldownMs));
            return static_cast<int64_t>(std::clamp(cfgMs, 0, 30000));
        }

        int64_t GetCameraSwitchGroupCooldownMs()
        {
            const int cfgMs = GetConfigInt("CameraSwitchGroupCooldownMs", static_cast<int>(kDefaultSwitchGroupCooldownMs));
            return static_cast<int64_t>(std::clamp(cfgMs, 0, 30000));
        }

        int64_t GetCameraSwitchOutsideGroupCooldownMs()
        {
            const int cfgMs = GetConfigInt("CameraSwitchOutsideGroupCooldownMs", static_cast<int>(kDefaultSwitchOutsideGroupCooldownMs));
            return static_cast<int64_t>(std::clamp(cfgMs, 0, 30000));
        }

        int64_t GetCameraSwitchTransitionOverheadMs()
        {
            const int cfgMs = GetConfigInt("CameraSwitchTransitionOverheadMs", static_cast<int>(kDefaultSwitchTransitionOverheadMs));
            return static_cast<int64_t>(std::clamp(cfgMs, 0, 10000));
        }

        void MarkCameraTransitionStarted(const std::chrono::steady_clock::time_point& now, int64_t transitionDurationMs)
        {
            if (transitionDurationMs <= 0)
                return;

            const auto finishAt = now + std::chrono::milliseconds(transitionDurationMs);
            if (g_CineCam.cameraTransitionFinishTime == std::chrono::steady_clock::time_point{} ||
                finishAt > g_CineCam.cameraTransitionFinishTime)
            {
                g_CineCam.cameraTransitionFinishTime = finishAt;
            }
        }

        int64_t GetRemainingTransitionLockMs(const std::chrono::steady_clock::time_point& now)
        {
            if (g_CineCam.cameraTransitionFinishTime == std::chrono::steady_clock::time_point{})
                return 0;

            const auto unlockAt = g_CineCam.cameraTransitionFinishTime +
                std::chrono::milliseconds(GetCameraSwitchTransitionOverheadMs());
            if (now >= unlockAt)
                return 0;

            return std::chrono::duration_cast<std::chrono::milliseconds>(unlockAt - now).count();
        }

        int64_t GetCameraCollisionRecoveryMs()
        {
            const int cfgMs = GetConfigInt("CameraCollisionRecoveryMs", static_cast<int>(kDefaultCameraCollisionRecoveryMs));
            return static_cast<int64_t>(std::clamp(cfgMs, 150, 10000));
        }

        void ComputeDynamicGroupBounds(int centerRank, int& outMinRank, int& outMaxRank)
        {
            const int clampedCenter = std::clamp(centerRank, kMinPlacementRank, kMaxPlacementRank);
            const int groupRadius = (std::max)(1, GetCameraPlacementGroupSize() - 1);
            outMinRank = std::clamp(clampedCenter - groupRadius, kMinPlacementRank, kMaxPlacementRank);
            outMaxRank = std::clamp(clampedCenter + groupRadius, kMinPlacementRank, kMaxPlacementRank);
        }

        void UpdateDynamicPlacementGroupCenter(int centerRank)
        {
            if (centerRank < kMinPlacementRank)
                return;

            const int clampedCenter = std::clamp(centerRank, kMinPlacementRank, kMaxPlacementRank);
            int minRank = kMinPlacementRank;
            int maxRank = kMaxPlacementRank;
            ComputeDynamicGroupBounds(clampedCenter, minRank, maxRank);
            g_CineCam.currentPlacementRank = clampedCenter;
            g_CineCam.groupMinRank = minRank;
            g_CineCam.groupMaxRank = maxRank;
        }

        int ResolveMarblePlacementRank(SDK::AMarble* marble, const std::string& fallbackName = "")
        {
            const InternalPlacementSnapshot* snapPtr = &GetInternalPlacementList();
            InternalPlacementSnapshot freshSnap{};
            if (!snapPtr->bValid)
            {
                if (UpdateInternalPlacementList(&freshSnap, false) && freshSnap.bValid)
                {
                    snapPtr = &freshSnap;
                }
            }

            if (snapPtr->bValid)
            {
                std::string targetName = fallbackName;
                if (targetName.empty() && MemoryHelpers::IsValidLiveUObject(marble))
                {
                    targetName = ExtractMarbleNameUtf8(marble);
                }

                for (const auto& entry : snapPtr->Entries)
                {
                    if ((marble && entry.Marble == marble) ||
                        (!targetName.empty() && EqualsIgnoreCase(entry.Name, targetName)))
                    {
                        if (entry.Rank >= kMinPlacementRank)
                        {
                            return std::clamp(entry.Rank, kMinPlacementRank, kMaxPlacementRank);
                        }
                    }
                }
            }
            return 0;
        }

        void SyncPlacementGroupToMarble(SDK::AMarble* marble, const std::string& fallbackName = "")
        {
            const int liveRank = ResolveMarblePlacementRank(marble, fallbackName);
            if (liveRank >= kMinPlacementRank)
            {
                UpdateDynamicPlacementGroupCenter(liveRank);
            }
        }

        int64_t RecordPlayerSwitchAndApplyCooldown(
            SDK::AMarble* prevMarble,
            const std::string& prevName,
            SDK::AMarble* newMarble,
            const std::string& newName,
            const std::chrono::steady_clock::time_point& now,
            int64_t transitionDurationMs = 0,
            SwitchCooldownInfo* outInfo = nullptr)
        {
            const int groupSize = GetCameraPlacementGroupSize();
            const int nearMaxDelta = GetCameraSwitchNearMaxDelta(groupSize);

            // Refresh previous marble's live rank first if it is still ranked; otherwise keep cached rank/group.
            int prevRank = g_CineCam.currentPlacementRank;
            if (MemoryHelpers::IsValidLiveUObject(prevMarble) || !prevName.empty())
            {
                const int livePrevRank = ResolveMarblePlacementRank(prevMarble, prevName);
                if (livePrevRank >= kMinPlacementRank)
                {
                    prevRank = livePrevRank;
                }
            }

            const int newRank = ResolveMarblePlacementRank(newMarble, newName);

            int64_t cooldownMs = GetCameraSwitchNearCooldownMs();
            const char* tierLabel = "initial";
            int delta = 0;

            if (prevRank >= kMinPlacementRank && newRank >= kMinPlacementRank)
            {
                int prevGroupMin = kMinPlacementRank;
                int prevGroupMax = kMaxPlacementRank;
                ComputeDynamicGroupBounds(prevRank, prevGroupMin, prevGroupMax);

                delta = std::abs(newRank - prevRank);
                const bool bInsideGroup = (newRank >= prevGroupMin && newRank <= prevGroupMax);
                if (bInsideGroup && delta <= nearMaxDelta)
                {
                    cooldownMs = GetCameraSwitchNearCooldownMs();
                    tierLabel = "in-group-near";
                }
                else if (bInsideGroup)
                {
                    cooldownMs = GetCameraSwitchGroupCooldownMs();
                    tierLabel = "in-group-far";
                }
                else
                {
                    cooldownMs = GetCameraSwitchOutsideGroupCooldownMs();
                    tierLabel = "outside-group";
                }
            }
            else if (prevRank >= kMinPlacementRank && newRank < kMinPlacementRank)
            {
                cooldownMs = GetCameraSwitchOutsideGroupCooldownMs();
                tierLabel = "outside-group";
            }

            if (newRank >= kMinPlacementRank)
            {
                UpdateDynamicPlacementGroupCenter(newRank);
            }

            const int64_t safeTransitionMs = (std::max)(transitionDurationMs, static_cast<int64_t>(0));
            const int64_t overheadMs = GetCameraSwitchTransitionOverheadMs();
            if (safeTransitionMs > 0)
            {
                MarkCameraTransitionStarted(now, safeTransitionMs);
            }

            // Always wait for the full transition to finish PLUS the tier cooldown (and at least transition overhead).
            const int64_t effectiveWaitMs = safeTransitionMs + (std::max)(cooldownMs, overheadMs);
            g_CineCam.lastPlayerSwitchTime = now;
            g_CineCam.lastPlayerSwitchCooldownMs = cooldownMs;
            g_CineCam.playerSwitchCooldownUntil = now + std::chrono::milliseconds(effectiveWaitMs);

            if (outInfo)
            {
                outInfo->PrevRank = prevRank;
                outInfo->NewRank = newRank;
                outInfo->Delta = delta;
                outInfo->GroupMin = g_CineCam.groupMinRank;
                outInfo->GroupMax = g_CineCam.groupMaxRank;
                outInfo->CooldownMs = cooldownMs;
                outInfo->TierLabel = tierLabel;
            }
            return cooldownMs;
        }

        int64_t GetRemainingPlayerSwitchDelayMs(const std::chrono::steady_clock::time_point& now)
        {
            int64_t cooldownRemMs = 0;
            if (g_CineCam.playerSwitchCooldownUntil != std::chrono::steady_clock::time_point{} &&
                now < g_CineCam.playerSwitchCooldownUntil)
            {
                cooldownRemMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                    g_CineCam.playerSwitchCooldownUntil - now).count();
            }

            const int64_t transitionRemMs = GetRemainingTransitionLockMs(now);
            return (std::max)(cooldownRemMs, transitionRemMs);
        }

        std::string FormatPlayerSwitchWaitMessage(int64_t remainingMs)
        {
            const double remSec = static_cast<double>((std::max)(remainingMs, static_cast<int64_t>(100))) / 1000.0;
            const double cdSec = static_cast<double>((std::max)(g_CineCam.lastPlayerSwitchCooldownMs, static_cast<int64_t>(0))) / 1000.0;
            char buf[160];
            if (cdSec > 0.0)
            {
                snprintf(buf, sizeof(buf),
                    "Camera just switched players (%.1fs cooldown). Please wait %.1f more second(s) before switching again.",
                    cdSec, remSec);
            }
            else
            {
                snprintf(buf, sizeof(buf),
                    "Camera just switched players. Please wait %.1f more second(s) before switching again.",
                    remSec);
            }
            return std::string(buf);
        }

        const char* AutoCameraShotTypeToString(SDK::ERaceAutoCameraShotType shot)
        {
            switch (shot)
            {
            case SDK::ERaceAutoCameraShotType::None: return "None";
            case SDK::ERaceAutoCameraShotType::Establishing: return "Establishing";
            case SDK::ERaceAutoCameraShotType::Pack: return "Pack";
            case SDK::ERaceAutoCameraShotType::Leader: return "Leader";
            case SDK::ERaceAutoCameraShotType::Chase: return "Chase";
            case SDK::ERaceAutoCameraShotType::PassBy: return "PassBy";
            case SDK::ERaceAutoCameraShotType::Bend: return "Bend";
            case SDK::ERaceAutoCameraShotType::Finish: return "Finish";
            case SDK::ERaceAutoCameraShotType::CloseFollow: return "CloseFollow";
            case SDK::ERaceAutoCameraShotType::JoinCloseUp: return "JoinCloseUp";
            case SDK::ERaceAutoCameraShotType::FinalMarbleEscape: return "FinalMarbleEscape";
            case SDK::ERaceAutoCameraShotType::ManualSpotlight: return "ManualSpotlight";
            case SDK::ERaceAutoCameraShotType::FinishOverview: return "FinishOverview";
            case SDK::ERaceAutoCameraShotType::HazardOverview: return "HazardOverview";
            default: return "Unknown";
            }
        }

        bool ContainsIgnoreCase(const std::string& haystack, const char* needle)
        {
            if (!needle || !*needle)
                return true;

            const size_t needleLen = std::strlen(needle);
            if (needleLen > haystack.size())
                return false;

            for (size_t i = 0; i + needleLen <= haystack.size(); ++i)
            {
                bool bMatch = true;
                for (size_t j = 0; j < needleLen; ++j)
                {
                    if (std::tolower(static_cast<unsigned char>(haystack[i + j])) !=
                        std::tolower(static_cast<unsigned char>(needle[j])))
                    {
                        bMatch = false;
                        break;
                    }
                }
                if (bMatch)
                    return true;
            }
            return false;
        }

        SDK::AMOSPlayerController* AsMOSPlayerController(SDK::APlayerController* pc)
        {
            SDK::UClass* mosPcClass = SDK::AMOSPlayerController::StaticClass();
            if (MemoryHelpers::IsValidLiveUObject(pc) && mosPcClass && pc->IsA(mosPcClass))
            {
                return static_cast<SDK::AMOSPlayerController*>(pc);
            }
            return nullptr;
        }

        SDK::AMarbleRacePlayerController* AsMarbleRacePlayerController(SDK::APlayerController* pc)
        {
            SDK::UClass* racePcClass = SDK::AMarbleRacePlayerController::StaticClass();
            if (MemoryHelpers::IsValidLiveUObject(pc) && racePcClass && pc->IsA(racePcClass))
            {
                return static_cast<SDK::AMarbleRacePlayerController*>(pc);
            }
            return nullptr;
        }

        bool IsNativeDirectorActive(SDK::AMOSPlayerController* mosPC)
        {
            if (!MemoryHelpers::IsValidLiveUObject(mosPC))
                return false;

            if (mosPC->IsProceduralRaceCameraActive())
                return true;

            SDK::ARaceAutoCameraDirector* director = mosPC->ProceduralRaceCameraDirector;
            if (MemoryHelpers::IsValidLiveUObject(director) && director->IsDirecting())
                return true;

            return false;
        }

        bool IsLiveWorldObject(SDK::UObject* obj, SDK::UWorld* world, SDK::UClass* levelClass)
        {
            if (!MemoryHelpers::IsValidLiveUObject(obj) || !MemoryHelpers::IsValidLiveUObject(world))
                return false;

            const uint32_t badFlags =
                static_cast<uint32_t>(SDK::EObjectFlags::ClassDefaultObject) |
                static_cast<uint32_t>(SDK::EObjectFlags::ArchetypeObject) |
                static_cast<uint32_t>(SDK::EObjectFlags::BeginDestroyed) |
                static_cast<uint32_t>(SDK::EObjectFlags::FinishDestroyed);
            if ((static_cast<uint32_t>(obj->Flags) & badFlags) != 0u)
                return false;

            SDK::UObject* cur = obj->Outer;
            for (int depth = 0; depth < 8 && MemoryHelpers::IsValidLiveUObject(cur); ++depth)
            {
                if (cur == world)
                    return true;
                if (levelClass && cur->IsA(levelClass))
                {
                    auto* lvl = static_cast<SDK::ULevel*>(cur);
                    if (lvl->OwningWorld == world)
                        return true;
                }
                cur = cur->Outer;
            }
            return false;
        }

        void DisableSpringArmCollision(SDK::USpringArmComponent* boom)
        {
            if (!MemoryHelpers::IsValidLiveUObject(boom))
                return;

            boom->bDoCollisionTest = 0;
            boom->ProbeSize = 0.0f;
            boom->ProbeChannel = kCameraNoCollisionChannel;
        }

        void DisablePrimitiveCollisionCompletely(SDK::UPrimitiveComponent* prim)
        {
            if (!MemoryHelpers::IsValidLiveUObject(prim))
                return;

            prim->SetCollisionEnabled(SDK::ECollisionEnabled::NoCollision);
            prim->SetCollisionResponseToAllChannels(SDK::ECollisionResponse::ECR_Ignore);
        }

        void DisableCameraActorPhysicalCollision(SDK::AActor* actor)
        {
            if (!MemoryHelpers::IsValidLiveUObject(actor))
                return;

            // Never disable physics collision on a marble actor itself; only disable its spring arm!
            SDK::UClass* marbleClass = SDK::AMarble::StaticClass();
            if (marbleClass && actor->IsA(marbleClass))
            {
                auto* marble = static_cast<SDK::AMarble*>(actor);
                DisableSpringArmCollision(marble->_CameraBoom);
                return;
            }

            actor->SetActorEnableCollision(false);

            if (SDK::UClass* primClass = SDK::UPrimitiveComponent::StaticClass())
            {
                SDK::TArray<SDK::UActorComponent*> comps = actor->K2_GetComponentsByClass(primClass);
                for (int i = 0; i < comps.Num(); ++i)
                {
                    if (MemoryHelpers::IsValidLiveUObject(comps[i]) && comps[i]->IsA(primClass))
                    {
                        DisablePrimitiveCollisionCompletely(static_cast<SDK::UPrimitiveComponent*>(comps[i]));
                    }
                }
            }

            if (SDK::UClass* boomClass = SDK::USpringArmComponent::StaticClass())
            {
                SDK::TArray<SDK::UActorComponent*> booms = actor->K2_GetComponentsByClass(boomClass);
                for (int i = 0; i < booms.Num(); ++i)
                {
                    if (MemoryHelpers::IsValidLiveUObject(booms[i]) && booms[i]->IsA(boomClass))
                    {
                        DisableSpringArmCollision(static_cast<SDK::USpringArmComponent*>(booms[i]));
                    }
                }
            }
        }

        void DisableWorldCameraCollision(
            SDK::UWorld* world,
            SDK::APlayerController* pc,
            SDK::ARaceAutoCameraDirector* director,
            bool bForceFullRescan)
        {
            if (!MemoryHelpers::IsValidLiveUObject(world))
            {
                world = SDK::UWorld::GetWorld();
            }
            if (!MemoryHelpers::IsValidLiveUObject(world))
                return;

            const auto now = std::chrono::steady_clock::now();
            const bool bWorldChanged = (g_CineCam.collisionClearedWorld != world);
            if (bWorldChanged || bForceFullRescan)
            {
                g_CineCam.collisionClearedWorld = world;
                g_CineCam.collisionClearedPrimitives.clear();
            }
            g_CineCam.lastWorldCollisionSweepTime = now;

            if (MemoryHelpers::IsValidLiveUObject(director))
            {
                DisableCameraActorPhysicalCollision(director);
            }

            if (MemoryHelpers::IsValidLiveUObject(pc))
            {
                if (MemoryHelpers::IsValidLiveUObject(pc->Pawn))
                {
                    DisableCameraActorPhysicalCollision(pc->Pawn);
                }
                if (MemoryHelpers::IsValidLiveUObject(pc->AcknowledgedPawn) && pc->AcknowledgedPawn != pc->Pawn)
                {
                    DisableCameraActorPhysicalCollision(pc->AcknowledgedPawn);
                }
                SDK::AActor* vt = pc->GetViewTarget();
                if (MemoryHelpers::IsValidLiveUObject(vt))
                {
                    DisableCameraActorPhysicalCollision(vt);
                }
            }

            if (!SDK::UObject::GObjects)
                return;

            SDK::UClass* levelClass = SDK::ULevel::StaticClass();
            SDK::UClass* primClass = SDK::UPrimitiveComponent::StaticClass();
            SDK::UClass* boomClass = SDK::USpringArmComponent::StaticClass();
            SDK::UClass* followCamClass = SDK::AFollowCamera::StaticClass();
            SDK::UClass* mosSpectatorClass = SDK::AMOSSpectatorPawn::StaticClass();
            SDK::UClass* defaultPawnClass = SDK::ADefaultPawn::StaticClass();
            SDK::UClass* bitEventClass = SDK::ABaseRaceBitEvent::StaticClass();

            int clearedPrimitives = 0;
            int clearedSpringArms = 0;

            const int numObjects = SDK::UObject::GObjects->Num();
            for (int i = 0; i < numObjects; ++i)
            {
                if (i >= SDK::UObject::GObjects->Num())
                    break;

                SDK::UObject* obj = SDK::UObject::GObjects->GetByIndex(i);
                if (!MemoryHelpers::IsValidLiveUObject(obj))
                    continue;

                const uintptr_t addr = reinterpret_cast<uintptr_t>(obj);
                if (!bForceFullRescan && g_CineCam.collisionClearedPrimitives.find(addr) != g_CineCam.collisionClearedPrimitives.end())
                    continue;

                if (primClass && obj->IsA(primClass))
                {
                    if (!IsLiveWorldObject(obj, world, levelClass))
                        continue;

                    g_CineCam.collisionClearedPrimitives.insert(addr);
                    auto* prim = static_cast<SDK::UPrimitiveComponent*>(obj);
                    if (prim->GetCollisionEnabled() == SDK::ECollisionEnabled::NoCollision)
                        continue;

                    bool bUpdated = false;
                    if (prim->GetCollisionResponseToChannel(SDK::ECollisionChannel::ECC_Camera) != SDK::ECollisionResponse::ECR_Ignore)
                    {
                        prim->SetCollisionResponseToChannel(SDK::ECollisionChannel::ECC_Camera, SDK::ECollisionResponse::ECR_Ignore);
                        bUpdated = true;
                    }
                    if (prim->GetCollisionResponseToChannel(kCameraNoCollisionChannel) != SDK::ECollisionResponse::ECR_Ignore)
                    {
                        prim->SetCollisionResponseToChannel(kCameraNoCollisionChannel, SDK::ECollisionResponse::ECR_Ignore);
                        bUpdated = true;
                    }
                    if (bUpdated)
                    {
                        clearedPrimitives++;
                    }
                }
                else if (boomClass && obj->IsA(boomClass))
                {
                    if (!IsLiveWorldObject(obj, world, levelClass))
                        continue;

                    g_CineCam.collisionClearedPrimitives.insert(addr);
                    auto* boom = static_cast<SDK::USpringArmComponent*>(obj);
                    if (boom->bDoCollisionTest != 0 || boom->ProbeSize != 0.0f || boom->ProbeChannel != kCameraNoCollisionChannel)
                    {
                        DisableSpringArmCollision(boom);
                        clearedSpringArms++;
                    }
                }
                else if (followCamClass && obj->IsA(followCamClass))
                {
                    if (!IsLiveWorldObject(obj, world, levelClass))
                        continue;

                    g_CineCam.collisionClearedPrimitives.insert(addr);
                    auto* followCam = static_cast<SDK::AFollowCamera*>(obj);
                    followCam->SetActorEnableCollision(false);
                    DisablePrimitiveCollisionCompletely(followCam->CollisionComponent);
                    DisableSpringArmCollision(followCam->CameraBoom);
                }
                else if (mosSpectatorClass && obj->IsA(mosSpectatorClass))
                {
                    if (!IsLiveWorldObject(obj, world, levelClass))
                        continue;

                    g_CineCam.collisionClearedPrimitives.insert(addr);
                    auto* specPawn = static_cast<SDK::AMOSSpectatorPawn*>(obj);
                    specPawn->SetActorEnableCollision(false);
                    DisablePrimitiveCollisionCompletely(specPawn->CameraCollision);
                }
                else if (defaultPawnClass && obj->IsA(defaultPawnClass))
                {
                    if (!IsLiveWorldObject(obj, world, levelClass))
                        continue;

                    g_CineCam.collisionClearedPrimitives.insert(addr);
                    auto* defPawn = static_cast<SDK::ADefaultPawn*>(obj);
                    defPawn->SetActorEnableCollision(false);
                    DisablePrimitiveCollisionCompletely(defPawn->CollisionComponent);
                }
                else if (bitEventClass && obj->IsA(bitEventClass))
                {
                    if (!IsLiveWorldObject(obj, world, levelClass))
                        continue;

                    g_CineCam.collisionClearedPrimitives.insert(addr);
                    auto* bitEvent = static_cast<SDK::ABaseRaceBitEvent*>(obj);
                    bitEvent->ViewTargetCameraCollisionProbeRadius = 0.0f;
                }
            }

            if ((bWorldChanged || bForceFullRescan) && (clearedPrimitives > 0 || clearedSpringArms > 0))
            {
                Logger::Printf("[Camera] Disabled camera collision across world (primitives=%d, springArms=%d, channels=ECC_Camera+GameTraceChannel50).\n",
                    clearedPrimitives,
                    clearedSpringArms);
            }
        }

        void RestoreDirectorSettings()
        {
            GameThreadHook::SetFastCameraTickActive(false);
            if (g_CineCam.bSavedDirectorSettings)
            {
                SDK::ARaceAutoCameraDirector* prevDirector = g_CineCam.lastDirector.GetIfValid();
                if (prevDirector)
                {
                    prevDirector->SetActorTickEnabled(true);
                    prevDirector->Settings = g_CineCam.origDirectorSettings;
                    prevDirector->SetActorEnableCollision(false);
                }
            }
            g_CineCam.bDirectorSpringActive = false;
            g_CineCam.activeObstacleKind = ETrackObstacleKind::None;
            g_CineCam.pendingObstacleKind = ETrackObstacleKind::None;
            g_CineCam.lastExitedObstacleKind = ETrackObstacleKind::None;
            g_CineCam.pendingObstacleStreak = 0;
            g_CineCam.springTargetMarble.Reset();
            g_CineCam.springLastStepTime = {};
            g_CineCam.springLastExitTime = {};
            g_CineCam.springLastBlockedSearchTime = {};
            g_CineCam.bHasSpringSmoothedFwd = false;
            g_CineCam.bHasSpringBlockedTarget = false;
            g_CineCam.directorStyleSwitchesSinceOrbit = 0;
            g_CineCam.directorSeedCycle = 0;
            g_CineCam.bHasPlinkoLockedYaw = false;
            g_CineCam.bHasSpringTunnelExit = false;
            g_CineCam.lastDirector.Reset();
            g_CineCam.bSavedDirectorSettings = false;
            g_CineCam.appliedDirectorDistMult = -1.0f;
        }

        void ConfigureDirectorSettings(
            SDK::ARaceAutoCameraDirector* director,
            float customDistanceMult,
            ECinematicDirectorStyle style = ECinematicDirectorStyle::WideBroadcast,
            bool bForceReapply = false)
        {
            if (!MemoryHelpers::IsValidLiveUObject(director))
                return;

            const float clampedCustomMult = std::clamp(customDistanceMult, 0.45f, 2.5f);
            if (!bForceReapply &&
                g_CineCam.bSavedDirectorSettings &&
                g_CineCam.lastDirector.GetIfValid() == director &&
                g_CineCam.appliedDirectorStyle == style &&
                std::abs(g_CineCam.appliedDirectorDistMult - clampedCustomMult) < 0.01f)
            {
                return;
            }

            if (!g_CineCam.bSavedDirectorSettings || g_CineCam.lastDirector.GetIfValid() != director)
            {
                RestoreDirectorSettings();
                g_CineCam.origDirectorSettings = director->Settings;
                g_CineCam.lastDirector.Store(director);
                g_CineCam.bSavedDirectorSettings = true;
            }

            g_CineCam.appliedDirectorDistMult = clampedCustomMult;
            g_CineCam.appliedDirectorStyle = style;

            const auto& orig = g_CineCam.origDirectorSettings;
            auto& s = director->Settings;
            s = orig;

            // Keep the director actor and all of its components completely collision-free.
            DisableCameraActorPhysicalCollision(director);

            // Style-specific cinematic framing & shot-selection parameters.
            float styleDistScale = 1.0f;
            float styleHeightScale = 1.18f;
            float styleFov = (orig.Framing.FieldOfView > 10.0f) ? orig.Framing.FieldOfView : 72.0f;
            float styleOccupancyScale = 0.80f;
            float minDistFloor = 460.0f;
            float prefMinDistFloor = 980.0f;
            float closeFollowFloor = 420.0f;
            float leadRoomStrength = (orig.Framing.LeadRoomThirdsStrength > 0.0f) ? orig.Framing.LeadRoomThirdsStrength : 0.25f;
            float anchoredPenalty = 0.0f;
            float closeFollowPenalty = 0.15f;
            float groupCoverageBoost = (orig.RaceCoverage.GroupCoverageScoreBoost > 0.0f) ? orig.RaceCoverage.GroupCoverageScoreBoost : 0.25f;
            float repeatShotPenalty = (std::max)(orig.Scoring.RepeatShotPenalty, 0.35f);
            float sameSidePenalty = (std::max)(orig.Scoring.SameSidePenalty, 0.28f);
            float continuityBonus = (orig.Scoring.CurrentPresentationContinuityBonus > 0.0f)
                ? orig.Scoring.CurrentPresentationContinuityBonus * 0.65f
                : 0.15f;
            float maxShotDwellSec = 7.5f;
            float minShotDwellSec = 2.6f;
            float blendSec = (std::max)(orig.Motion.ShotTransitionBlendSeconds, 1.05f);
            float catchUpBoost = 1.20f;
            float passByLeadMult = 1.05f;
            float bendLookAheadMult = 1.10f;
            float leaderBattleBoost = (std::max)(orig.Story.LeaderBattleScoreBoost, 0.45f);
            float congestionBoost = (std::max)(orig.Story.CongestionScoreBoost, 0.35f);

            switch (style)
            {
            case ECinematicDirectorStyle::WideBroadcast:
                styleDistScale = 1.15f;
                styleHeightScale = 1.55f;
                styleFov = 78.0f;
                styleOccupancyScale = 0.72f;
                minDistFloor = 640.0f;
                prefMinDistFloor = 1200.0f;
                groupCoverageBoost = (std::max)(orig.RaceCoverage.GroupCoverageScoreBoost * 1.45f, 0.55f);
                anchoredPenalty = 0.05f;
                closeFollowPenalty = 0.45f;
                blendSec = (std::max)(orig.Motion.ShotTransitionBlendSeconds, 1.20f);
                break;

            case ECinematicDirectorStyle::HighCrane:
                // High broadcast crane vantage - clears side rails, ramps, and undulating terrain.
                styleDistScale = 1.18f;
                styleHeightScale = 2.00f;
                styleFov = 74.0f;
                styleOccupancyScale = 0.72f;
                minDistFloor = 660.0f;
                prefMinDistFloor = 1220.0f;
                groupCoverageBoost = (std::max)(orig.RaceCoverage.GroupCoverageScoreBoost * 1.55f, 0.62f);
                anchoredPenalty = 0.02f;
                closeFollowPenalty = 0.45f;
                blendSec = (std::max)(orig.Motion.ShotTransitionBlendSeconds, 1.18f);
                break;

            case ECinematicDirectorStyle::SkylineAerial:
                // High-altitude sweeping aerial panorama showing wide sections of the course ahead.
                styleDistScale = 1.32f;
                styleHeightScale = 2.40f;
                styleFov = 80.0f;
                styleOccupancyScale = 0.66f;
                minDistFloor = 780.0f;
                prefMinDistFloor = 1420.0f;
                groupCoverageBoost = (std::max)(orig.RaceCoverage.GroupCoverageScoreBoost * 1.75f, 0.75f);
                anchoredPenalty = 0.06f;
                closeFollowPenalty = 0.60f;
                blendSec = (std::max)(orig.Motion.ShotTransitionBlendSeconds, 1.25f);
                break;

            case ECinematicDirectorStyle::TopDownOverview:
                // Steep near-bird's-eye overview for obstacle clusters, forks, spirals, and multi-lane drops.
                styleDistScale = 1.08f;
                styleHeightScale = 2.75f;
                styleFov = 76.0f;
                styleOccupancyScale = 0.74f;
                minDistFloor = 600.0f;
                prefMinDistFloor = 1150.0f;
                groupCoverageBoost = (std::max)(orig.RaceCoverage.GroupCoverageScoreBoost * 1.60f, 0.68f);
                anchoredPenalty = 0.0f;
                closeFollowPenalty = 0.35f;
                blendSec = (std::max)(orig.Motion.ShotTransitionBlendSeconds, 1.15f);
                break;

            case ECinematicDirectorStyle::HeroLowChase:
                styleDistScale = 0.96f;
                styleHeightScale = 0.85f;
                styleFov = 66.0f;
                styleOccupancyScale = 0.86f;
                minDistFloor = 460.0f;
                prefMinDistFloor = 920.0f;
                leadRoomStrength = (std::max)(orig.Framing.LeadRoomThirdsStrength, 0.42f);
                anchoredPenalty = 0.12f;
                closeFollowPenalty = 0.10f;
                repeatShotPenalty = (std::max)(orig.Scoring.RepeatShotPenalty, 0.42f);
                break;

            case ECinematicDirectorStyle::CornerSweep:
                // Actively encourages Bend and PassBy anchored sweeping camera angles around turns.
                styleDistScale = 1.04f;
                styleHeightScale = 1.32f;
                styleFov = 70.0f;
                styleOccupancyScale = 0.82f;
                minDistFloor = 440.0f;
                prefMinDistFloor = 960.0f;
                anchoredPenalty = 0.0f;
                closeFollowPenalty = 0.25f;
                passByLeadMult = 1.35f;
                bendLookAheadMult = 1.45f;
                repeatShotPenalty = (std::max)(orig.Scoring.RepeatShotPenalty, 0.55f);
                sameSidePenalty = (std::max)(orig.Scoring.SameSidePenalty, 0.45f);
                continuityBonus = 0.05f;
                maxShotDwellSec = 6.0f;
                break;

            case ECinematicDirectorStyle::DropDive:
                // High vantage + rapid smooth catch-up so sudden vertical height drops stay framed and clear.
                styleDistScale = 1.08f;
                styleHeightScale = 1.95f;
                styleFov = 76.0f;
                styleOccupancyScale = 0.76f;
                minDistFloor = 440.0f;
                prefMinDistFloor = 1040.0f;
                anchoredPenalty = 0.0f;
                closeFollowPenalty = 0.05f;
                catchUpBoost = 1.55f;
                blendSec = (std::max)(orig.Motion.ShotTransitionBlendSeconds, 1.15f);
                break;

            case ECinematicDirectorStyle::DuelTight:
                // Telephoto close-up pursuit for battles and solo dramatic hero framing (unlocks CloseFollow & Leader).
                styleDistScale = 0.86f;
                styleHeightScale = 1.10f;
                styleFov = 60.0f;
                styleOccupancyScale = 0.95f;
                minDistFloor = 360.0f;
                prefMinDistFloor = 780.0f;
                closeFollowFloor = 360.0f;
                anchoredPenalty = 0.08f;
                closeFollowPenalty = 0.0f;
                leaderBattleBoost = (std::max)(orig.Story.LeaderBattleScoreBoost * 1.65f, 0.85f);
                repeatShotPenalty = (std::max)(orig.Scoring.RepeatShotPenalty, 0.45f);
                continuityBonus = 0.08f;
                maxShotDwellSec = 6.2f;
                break;

            case ECinematicDirectorStyle::PackHeli:
                // Sweeping overhead chopper vantage framing multi-marble packs and hazards.
                styleDistScale = 1.12f;
                styleHeightScale = 1.75f;
                styleFov = 75.0f;
                styleOccupancyScale = 0.74f;
                minDistFloor = 580.0f;
                prefMinDistFloor = 1140.0f;
                groupCoverageBoost = (std::max)(orig.RaceCoverage.GroupCoverageScoreBoost * 1.70f, 0.75f);
                congestionBoost = (std::max)(orig.Story.CongestionScoreBoost * 1.65f, 0.70f);
                anchoredPenalty = 0.04f;
                closeFollowPenalty = 0.40f;
                break;

            case ECinematicDirectorStyle::FinalSprint:
                // Dramatic closing stretch with wider side-switching and pass-by energy.
                styleDistScale = 0.96f;
                styleHeightScale = 1.18f;
                styleFov = 65.0f;
                styleOccupancyScale = 0.88f;
                minDistFloor = 420.0f;
                prefMinDistFloor = 900.0f;
                anchoredPenalty = 0.0f;
                closeFollowPenalty = 0.05f;
                passByLeadMult = 1.25f;
                leaderBattleBoost = (std::max)(orig.Story.LeaderBattleScoreBoost * 1.50f, 0.75f);
                break;

            case ECinematicDirectorStyle::ClearanceRecovery:
                // Anti-occlusion profile: permits tighter indoor/under-roof distances and high/side escape angles.
                styleDistScale = 0.72f;
                styleHeightScale = 1.85f;
                styleFov = 74.0f;
                styleOccupancyScale = 0.90f;
                minDistFloor = 240.0f;
                prefMinDistFloor = 460.0f;
                closeFollowFloor = 260.0f;
                anchoredPenalty = 0.0f;
                closeFollowPenalty = 0.0f;
                repeatShotPenalty = 0.75f;
                sameSidePenalty = 0.65f;
                continuityBonus = 0.0f;
                maxShotDwellSec = 4.5f;
                minShotDwellSec = 1.4f;
                catchUpBoost = 1.40f;
                blendSec = (std::max)(orig.Motion.ShotTransitionBlendSeconds, 0.95f);
                break;
            }

            // Distance & framing driven by base preference, user distance override, and active cinematic style.
            const float distMult = kBaseDirectorDistanceScale * styleDistScale * clampedCustomMult;
            s.Framing.FieldOfView = styleFov;
            s.Framing.MinimumDistance = (style == ECinematicDirectorStyle::ClearanceRecovery)
                ? minDistFloor * clampedCustomMult
                : (std::max)(orig.Framing.MinimumDistance * (0.85f * styleDistScale * clampedCustomMult), minDistFloor * clampedCustomMult);
            s.Framing.MaximumDistance = (std::max)(orig.Framing.MaximumDistance * (distMult * 1.10f), 3800.0f * clampedCustomMult);
            s.Framing.LeadRoomThirdsStrength = leadRoomStrength;
            if (orig.Framing.FrameOccupancy > 0.0f)
            {
                s.Framing.FrameOccupancy = std::clamp(orig.Framing.FrameOccupancy * styleOccupancyScale, 0.22f, 0.88f);
            }

            if (orig.Geometry.EstablishingDistanceScale > 0.0f) s.Geometry.EstablishingDistanceScale = orig.Geometry.EstablishingDistanceScale * distMult;
            if (orig.Geometry.PackDistanceScale > 0.0f) s.Geometry.PackDistanceScale = orig.Geometry.PackDistanceScale * distMult;
            if (orig.Geometry.LeaderDistanceScale > 0.0f) s.Geometry.LeaderDistanceScale = orig.Geometry.LeaderDistanceScale * distMult;
            if (orig.Geometry.ChaseDistanceScale > 0.0f) s.Geometry.ChaseDistanceScale = orig.Geometry.ChaseDistanceScale * distMult;
            s.Geometry.CloseFollowDistance = (style == ECinematicDirectorStyle::ClearanceRecovery)
                ? closeFollowFloor * clampedCustomMult
                : (std::max)(orig.Geometry.CloseFollowDistance * (styleDistScale * clampedCustomMult), closeFollowFloor * clampedCustomMult);

            if (orig.Geometry.EstablishingHeightScale > 0.0f) s.Geometry.EstablishingHeightScale = orig.Geometry.EstablishingHeightScale * styleHeightScale;
            if (orig.Geometry.PackHeightScale > 0.0f) s.Geometry.PackHeightScale = orig.Geometry.PackHeightScale * styleHeightScale;
            if (orig.Geometry.LeaderHeightScale > 0.0f) s.Geometry.LeaderHeightScale = orig.Geometry.LeaderHeightScale * (styleHeightScale * 1.04f);
            if (orig.Geometry.ChaseHeightScale > 0.0f) s.Geometry.ChaseHeightScale = orig.Geometry.ChaseHeightScale * (styleHeightScale * 1.04f);
            if (orig.Geometry.CloseFollowHeight > 0.0f) s.Geometry.CloseFollowHeight = orig.Geometry.CloseFollowHeight * styleHeightScale;
            if (orig.Geometry.PassByLeadDistance > 0.0f) s.Geometry.PassByLeadDistance = orig.Geometry.PassByLeadDistance * passByLeadMult;
            if (orig.Geometry.BendRouteLookAheadDistance > 0.0f) s.Geometry.BendRouteLookAheadDistance = orig.Geometry.BendRouteLookAheadDistance * bendLookAheadMult;

            s.RaceCoverage.PreferredMinimumDistance = (style == ECinematicDirectorStyle::ClearanceRecovery)
                ? prefMinDistFloor * clampedCustomMult
                : (std::max)(orig.RaceCoverage.PreferredMinimumDistance * distMult, prefMinDistFloor * clampedCustomMult);
            if (orig.RaceCoverage.PreferredHeightScale > 0.0f) s.RaceCoverage.PreferredHeightScale = orig.RaceCoverage.PreferredHeightScale * styleHeightScale;
            s.RaceCoverage.FieldOfView = styleFov;
            s.RaceCoverage.GroupCoverageScoreBoost = groupCoverageBoost;
            s.RaceCoverage.AnchoredActionScorePenalty = anchoredPenalty;
            if (orig.RaceCoverage.FrameOccupancy > 0.0f)
            {
                s.RaceCoverage.FrameOccupancy = std::clamp(orig.RaceCoverage.FrameOccupancy * styleOccupancyScale, 0.22f, 0.88f);
            }

            s.Laps.PreferredMinimumDistance = (style == ECinematicDirectorStyle::ClearanceRecovery)
                ? prefMinDistFloor * clampedCustomMult
                : (std::max)(orig.Laps.PreferredMinimumDistance * distMult, prefMinDistFloor * clampedCustomMult);
            if (orig.Laps.PreferredHeightScale > 0.0f) s.Laps.PreferredHeightScale = orig.Laps.PreferredHeightScale * styleHeightScale;

            if (orig.FinishCoverage.MinimumRadius > 0.0f) s.FinishCoverage.MinimumRadius = orig.FinishCoverage.MinimumRadius * distMult;
            if (orig.FinishCoverage.MaximumRadius > 0.0f) s.FinishCoverage.MaximumRadius = orig.FinishCoverage.MaximumRadius * distMult;
            s.FinishCoverage.IdleHoldSeconds = (orig.FinishCoverage.IdleHoldSeconds > 0.0f)
                ? (std::min)(orig.FinishCoverage.IdleHoldSeconds, 1.2f)
                : 1.2f;
            s.Story.FinishHoldSeconds = (orig.Story.FinishHoldSeconds > 0.0f)
                ? (std::min)(orig.Story.FinishHoldSeconds, 1.2f)
                : 1.2f;
            s.Story.LeaderBattleScoreBoost = leaderBattleBoost;
            s.Story.CongestionScoreBoost = congestionBoost;
            s.Story.OvertakeScoreBoost = (std::max)(orig.Story.OvertakeScoreBoost, 0.55f);
            s.Story.FinalStretchScoreBoost = (std::max)(orig.Story.FinalStretchScoreBoost, 0.65f);

            // Fully disable physical camera collision retraction/snagging on the native director:
            // route its collision channel to GameTraceChannel50 (cleared to ECR_Ignore on every world primitive
            // alongside ECC_Camera), zero probe/clearance/detour, and avoid 0.0f retraction speed (UE FInterpTo
            // treats <= 0 as an instant snap).
            s.Collision.CameraCollisionChannel = kCameraNoCollisionChannel;
            s.Collision.CameraProbeRadius = 0.0f;
            s.Collision.CollisionClearance = 0.0f;
            s.Collision.MinimumCameraPathClearFraction = 0.0f;
            s.Collision.SubjectVisibilityProbeScale = 0.0f;
            s.Collision.MinimumVisibleSubjectFraction = (style == ECinematicDirectorStyle::ClearanceRecovery)
                ? 0.55f
                : (std::max)(orig.Collision.MinimumVisibleSubjectFraction, 0.65f);
            s.Collision.MaximumOcclusionFraction = (orig.Collision.MaximumOcclusionFraction > 0.0f)
                ? (std::min)(orig.Collision.MaximumOcclusionFraction, 0.25f)
                : 0.25f;
            s.Collision.MaximumCandidatesWithLineOfSight = (std::max)(orig.Collision.MaximumCandidatesWithLineOfSight, 36);
            s.Collision.MaximumRecoveryCandidatesWithLineOfSight = (std::max)(orig.Collision.MaximumRecoveryCandidatesWithLineOfSight, 36);
            s.Collision.VisibilityLookAheadSeconds = (style == ECinematicDirectorStyle::DropDive)
                ? (std::max)(orig.Collision.VisibilityLookAheadSeconds, 1.05f)
                : (std::max)(orig.Collision.VisibilityLookAheadSeconds, 0.75f);
            s.Collision.PredictedObstructionGraceSeconds = (std::max)(orig.Collision.PredictedObstructionGraceSeconds, 1.25f);

            // Shot selection & scoring parameters: ensure every shot transition fully completes + cooldown/overhead
            // before the native Broadcast Director can switch shots or marbles (prevents rapid 2-3x/sec cuts).
            const float overheadSec = static_cast<float>(GetCameraSwitchTransitionOverheadMs()) / 1000.0f;
            const float nearCooldownSec = static_cast<float>(GetCameraSwitchNearCooldownMs()) / 1000.0f;
            const float smoothHoldSec = std::clamp(nearCooldownSec + overheadSec, 2.0f, 8.0f);
            const float smoothMinDwellSec = (style == ECinematicDirectorStyle::ClearanceRecovery)
                ? (blendSec + (std::max)(overheadSec, 1.0f))
                : (std::max)(minShotDwellSec, blendSec + smoothHoldSec);
            const float smoothMaxDwellSec = (std::max)(maxShotDwellSec, smoothMinDwellSec + 4.0f);

            s.ShotSelection.MinimumInterruptDwellSeconds = (std::max)(
                orig.ShotSelection.MinimumInterruptDwellSeconds,
                blendSec + std::clamp(nearCooldownSec, 1.5f, 6.0f));
            s.ShotSelection.MinimumShotDwellSeconds = (std::max)(orig.ShotSelection.MinimumShotDwellSeconds, smoothMinDwellSec);
            s.ShotSelection.MaximumShotDwellSeconds = (std::max)(orig.ShotSelection.MaximumShotDwellSeconds, smoothMaxDwellSec);
            s.ShotSelection.CurrentShotFailureGraceSeconds = (std::max)(orig.ShotSelection.CurrentShotFailureGraceSeconds, 1.80f);
            s.ShotSelection.ShotCooldownSeconds = (std::max)(orig.ShotSelection.ShotCooldownSeconds, blendSec + std::clamp(nearCooldownSec, 1.5f, 6.0f));
            s.ShotSelection.StoryInterruptCooldownSeconds = (std::max)(orig.ShotSelection.StoryInterruptCooldownSeconds, 4.5f);
            s.ShotSelection.ScoreHysteresis = (std::max)(orig.ShotSelection.ScoreHysteresis, 0.28f);
            s.ShotSelection.MaximumAnchoredPanDegrees = (std::max)(orig.ShotSelection.MaximumAnchoredPanDegrees, 165.0f);
            s.ShotSelection.MaximumAnchoredShotDwellSeconds = (std::max)(orig.ShotSelection.MaximumAnchoredShotDwellSeconds, 6.5f);

            s.Scoring.RotationPenaltyPer90Degrees = (orig.Scoring.RotationPenaltyPer90Degrees > 0.0f)
                ? orig.Scoring.RotationPenaltyPer90Degrees * 0.20f
                : 0.04f;
            s.Scoring.MovementPenaltyPer1000Units = (orig.Scoring.MovementPenaltyPer1000Units > 0.0f)
                ? orig.Scoring.MovementPenaltyPer1000Units * 0.35f
                : 0.05f;
            s.Scoring.RepeatShotPenalty = (std::max)(repeatShotPenalty, 0.45f);
            s.Scoring.SameSidePenalty = (std::max)(sameSidePenalty, 0.58f);
            s.Scoring.BlockedTransitionPenalty = 0.0f;
            s.Scoring.CloseFollowFallbackPenalty = closeFollowPenalty;
            s.Scoring.CurrentPresentationContinuityBonus = (std::max)(orig.Scoring.CurrentPresentationContinuityBonus, 0.30f);
            s.Scoring.FutureClearanceWeight = (std::max)(orig.Scoring.FutureClearanceWeight, 0.35f);

            // Allow free dynamic heading sweeps & orbital arcs instead of locking to one fixed rotation per shot.
            s.FinishCoverage.OrbitArcDegrees = (std::max)(orig.FinishCoverage.OrbitArcDegrees, 135.0f);
            s.FinishCoverage.MaximumOrbitSpeedDegreesPerSecond = (std::max)(orig.FinishCoverage.MaximumOrbitSpeedDegreesPerSecond, 32.0f);
            s.Motion.RouteFreeHeadingInterpolationSpeed = (std::max)(orig.Motion.RouteFreeHeadingInterpolationSpeed * 1.45f, 3.2f);
            s.Motion.MaximumRouteFreeHeadingSpeedDegreesPerSecond = (std::max)(orig.Motion.MaximumRouteFreeHeadingSpeedDegreesPerSecond * 1.45f, 75.0f);

            // Smooth cinematic blends over hard cuts when switching angles or recovering from occlusion.
            s.Motion.ShotTransitionBlendSeconds = blendSec;
            s.Motion.MaximumBlendCameraDistance = (std::max)(orig.Motion.MaximumBlendCameraDistance * 3.5f, 9000.0f);
            s.Motion.MaximumBlendAngleDegrees = (std::max)(orig.Motion.MaximumBlendAngleDegrees, 180.0f);
            s.Motion.MaximumBlendFocusDistance = (std::max)(orig.Motion.MaximumBlendFocusDistance * 3.5f, 7000.0f);
            s.Motion.MaximumBlendFieldOfViewChangeDegrees = (std::max)(orig.Motion.MaximumBlendFieldOfViewChangeDegrees, 55.0f);
            s.Motion.FieldOfViewInterpolationSpeed = (orig.Motion.FieldOfViewInterpolationSpeed > 0.0f)
                ? std::clamp(orig.Motion.FieldOfViewInterpolationSpeed, 2.5f, 4.5f)
                : 3.4f;
            if (orig.Motion.MaximumFieldOfViewSpeedDegreesPerSecond > 0.0f)
            {
                s.Motion.MaximumFieldOfViewSpeedDegreesPerSecond = (std::min)(orig.Motion.MaximumFieldOfViewSpeedDegreesPerSecond, 38.0f);
            }

            // Smooth tracking and drop catch-up without twitchy/snappy retraction.
            if (orig.Motion.PositionInterpolationSpeed > 0.0f) s.Motion.PositionInterpolationSpeed = orig.Motion.PositionInterpolationSpeed;
            s.Motion.CatchUpPositionInterpolationSpeed = (std::max)(orig.Motion.CatchUpPositionInterpolationSpeed * catchUpBoost, 6.5f);
            if (orig.Motion.RotationInterpolationSpeed > 0.0f) s.Motion.RotationInterpolationSpeed = orig.Motion.RotationInterpolationSpeed * 0.90f;
            if (orig.Motion.MaximumRotationSpeedDegreesPerSecond > 0.0f)
            {
                s.Motion.MaximumRotationSpeedDegreesPerSecond = (std::min)(orig.Motion.MaximumRotationSpeedDegreesPerSecond, 145.0f);
            }
            if (orig.Motion.MaximumMovementSpeed > 0.0f) s.Motion.MaximumMovementSpeed = orig.Motion.MaximumMovementSpeed * 1.25f;
            if (orig.Motion.MaximumCatchUpMovementSpeed > 0.0f) s.Motion.MaximumCatchUpMovementSpeed = orig.Motion.MaximumCatchUpMovementSpeed * (catchUpBoost * 1.20f);
            s.Motion.MaximumTransitionDetour = 0.0f;
            s.Motion.CollisionRetractionSpeed = 0.01f;
        }

        void StopNativeDirector(SDK::APlayerController* pc)
        {
            RestoreDirectorSettings();
            SDK::AMOSPlayerController* mosPC = AsMOSPlayerController(pc);
            if (!mosPC)
                return;

            if (mosPC->IsProceduralRaceCameraActive())
            {
                mosPC->ToggleProceduralRaceCamera();
            }

            SDK::ARaceAutoCameraDirector* director = mosPC->ProceduralRaceCameraDirector;
            if (MemoryHelpers::IsValidLiveUObject(director) && director->IsDirecting())
            {
                director->StopDirecting();
            }
        }

        bool IsPlayerCardCurrentlyVisible(SDK::AMarbleRaceHUDY2* HUD)
        {
            if (!MemoryHelpers::IsValidLiveUObject(HUD) ||
                !MemoryHelpers::IsValidLiveUObject(HUD->MarbleRaceWidget))
            {
                return false;
            }

            SDK::UPlayerCardWidget* cardWidget = HUD->MarbleRaceWidget->PlayerCardWidget;
            return MemoryHelpers::IsValidLiveUObject(cardWidget) && cardWidget->IsVisible();
        }

        void HideRacePlayerCard()
        {
            SDK::AMarbleRaceHUDY2* HUD = GetActiveMarbleHUD();
            if (!MemoryHelpers::IsValidLiveUObject(HUD))
                return;

            HUD->SetPlayerCardVisible(false);
            if (IsPlayerCardCurrentlyVisible(HUD))
            {
                HUD->MarbleRaceWidget->K2_SetPlayerCardVisibility(false);
            }
        }

        bool TryStartNativeDirector(SDK::APlayerController* pc, float customDistanceMult, std::string* outShotName)
        {
            if (outShotName)
                outShotName->clear();

            SDK::AMOSPlayerController* mosPC = AsMOSPlayerController(pc);
            if (!mosPC)
                return false;

            // Clear camera collision channels across the active world BEFORE starting the director
            // so the very first planning/motion frame has zero camera collision.
            DisableWorldCameraCollision(SDK::UWorld::GetWorld(), pc, mosPC->ProceduralRaceCameraDirector, true);
            if (MemoryHelpers::IsValidLiveUObject(mosPC->ProceduralRaceCameraDirector))
            {
                auto& preS = mosPC->ProceduralRaceCameraDirector->Settings;
                preS.Collision.CameraCollisionChannel = kCameraNoCollisionChannel;
                preS.Collision.CameraProbeRadius = 0.0f;
                preS.Collision.CollisionClearance = 0.0f;
                preS.Collision.MinimumCameraPathClearFraction = 0.0f;
                preS.Collision.SubjectVisibilityProbeScale = 0.0f;
                preS.Motion.MaximumTransitionDetour = 0.0f;
                preS.Motion.CollisionRetractionSpeed = 0.01f;
                DisableCameraActorPhysicalCollision(mosPC->ProceduralRaceCameraDirector);
            }

            if (!IsNativeDirectorActive(mosPC))
            {
                mosPC->ToggleProceduralRaceCamera();
                if (!IsNativeDirectorActive(mosPC) &&
                    MemoryHelpers::IsValidLiveUObject(mosPC->ProceduralRaceCameraDirector))
                {
                    mosPC->ProceduralRaceCameraDirector->StartDirecting(mosPC);
                }
            }

            if (!IsNativeDirectorActive(mosPC))
                return false;

            const auto now = std::chrono::steady_clock::now();
            g_CineCam.bUsingNativeDirector = true;
            g_CineCam.bDirectorRecoveryToChase = false;
            g_CineCam.bSuppressPlayerCard = false;
            g_CineCam.bOcclusionOverrideActive = false;
            g_CineCam.directorWatchdogLastCheck = now;
            g_CineCam.directorBlockedSince = {};
            g_CineCam.directorClearSince = {};
            g_CineCam.directorLastReplanTime = {};
            g_CineCam.directorFinishShotSince = {};
            g_CineCam.directorStyleChangedAt = now;
            g_CineCam.directorLastStyleEval = now;
            g_CineCam.directorLastLeaderYawTime = {};
            g_CineCam.directorLastObstacleEval = {};
            g_CineCam.directorSpringEnteredAt = {};
            g_CineCam.directorSpringClearSince = {};
            g_CineCam.activeDirectorStyle = ECinematicDirectorStyle::HighCrane;
            g_CineCam.prevDirectorStyle = ECinematicDirectorStyle::WideBroadcast;
            g_CineCam.bDirectorInBlockedRecovery = false;
            g_CineCam.directorBlockedReplanCount = 0;
            g_CineCam.bHasPrevLeaderMoveYaw = false;
            g_CineCam.smoothedLeaderYawRate = 0.0f;
            g_CineCam.bDirectorSpringActive = false;
            g_CineCam.activeObstacleKind = ETrackObstacleKind::None;
            g_CineCam.pendingObstacleKind = ETrackObstacleKind::None;
            g_CineCam.pendingObstacleStreak = 0;
            g_CineCam.directorStyleSwitchesSinceOrbit = 0;
            g_CineCam.directorSeedCycle = 0;
            g_CineCam.bHasPlinkoLockedYaw = false;
            g_CineCam.bHasSpringTunnelExit = false;
            g_CineCam.lastLoggedShot = -1;
            g_CineCam.pendingViewedPlayer.clear();
            g_CineCam.pendingViewedPlayerStreak = 0;
            g_CineCam.directorShotChangeWindowStart = {};
            g_CineCam.directorShotChangesInWindow = 0;
            g_CineCam.lastTrackedDirectorMarbleLastTrackLeftM = -1.0f;
            g_CineCam.cameraCollisionSince = {};
            g_CineCam.cameraCollisionClearSince = {};
            g_CineCam.lastCollisionRecoveryTime = {};
            g_CineCam.collisionRecoveryStreak = 0;
            g_CineCam.prevDirectorTelemetryCollisionFrames = 0;
            g_CineCam.bHasPrevDirectorTelemetry = false;
            g_CineCam.lastCollisionHitName.clear();
            HideRacePlayerCard();

            std::string shotName = "Broadcast";
            if (MemoryHelpers::IsValidLiveUObject(mosPC->ProceduralRaceCameraDirector))
            {
                mosPC->ProceduralRaceCameraDirector->SetActorTickEnabled(true);
                ConfigureDirectorSettings(mosPC->ProceduralRaceCameraDirector, customDistanceMult, g_CineCam.activeDirectorStyle, true);
                DisableWorldCameraCollision(SDK::UWorld::GetWorld(), pc, mosPC->ProceduralRaceCameraDirector, false);
                const auto shot = mosPC->ProceduralRaceCameraDirector->GetActiveShot();
                g_CineCam.lastLoggedShot = static_cast<int>(shot);
                shotName = AutoCameraShotTypeToString(shot);
            }

            if (outShotName)
                *outShotName = shotName;
            return true;
        }

        double NormalizeAngleDeg(double deg)
        {
            if (!std::isfinite(deg))
                return 0.0;
            deg = std::fmod(deg, 360.0);
            if (deg > 180.0)
                deg -= 360.0;
            else if (deg <= -180.0)
                deg += 360.0;
            return deg;
        }

        void ZeroMarbleCameraComponentRoll(SDK::AMarble* marble)
        {
            if (!MemoryHelpers::IsValidLiveUObject(marble))
                return;

            const SDK::FRotator zeroRelRot{ 0.0, 0.0, 0.0 };
            if (MemoryHelpers::IsValidLiveUObject(marble->CameraComponent))
            {
                marble->CameraComponent->bUsePawnControlRotation = 0;
                SDK::FHitResult camHit{};
                marble->CameraComponent->K2_SetRelativeRotation(zeroRelRot, false, &camHit, true);
            }
            if (MemoryHelpers::IsValidLiveUObject(marble->CineCameraComponent))
            {
                marble->CineCameraComponent->bUsePawnControlRotation = 0;
                SDK::FHitResult cineHit{};
                marble->CineCameraComponent->K2_SetRelativeRotation(zeroRelRot, false, &cineHit, true);
            }
        }

        void StabilizeMarbleCameraBoom(
            SDK::AMarble* marble,
            float worldYawDeg,
            float worldPitchDeg,
            bool bApplyRotationNow,
            bool bDisableRotationLag)
        {
            if (!MemoryHelpers::IsValidLiveUObject(marble))
                return;

            if (MemoryHelpers::IsValidLiveUObject(marble->_CameraBoom))
            {
                SDK::USpringArmComponent* boom = marble->_CameraBoom;
                DisableSpringArmCollision(boom);
                boom->bUsePawnControlRotation = 0;
                boom->bInheritPitch = 0;
                boom->bInheritYaw = 0;
                boom->bInheritRoll = 0;
                boom->bAbsoluteRotation = 1;
                if (bDisableRotationLag)
                {
                    boom->bEnableCameraRotationLag = 0;
                }
                if (bApplyRotationNow)
                {
                    SDK::FRotator levelRot{};
                    levelRot.Pitch = static_cast<double>(std::clamp(worldPitchDeg, -85.0f, -10.0f));
                    levelRot.Yaw = NormalizeAngleDeg(static_cast<double>(worldYawDeg));
                    levelRot.Roll = 0.0;
                    SDK::FHitResult sweepHit{};
                    boom->K2_SetWorldRotation(levelRot, false, &sweepHit, true);
                    marble->_SpringArmRotation = levelRot;
                }
            }

            ZeroMarbleCameraComponentRoll(marble);
        }

        void RestoreBoomOnLastMarble(bool bFullRestore = false)
        {
            if (g_CineCam.bSavedBoom)
            {
                SDK::AMarble* prevMarble = g_CineCam.lastBoomMarble.GetIfValid();
                if (prevMarble && MemoryHelpers::IsValidLiveUObject(prevMarble->_CameraBoom))
                {
                    SDK::USpringArmComponent* boom = prevMarble->_CameraBoom;
                    DisableSpringArmCollision(boom);
                    if (bFullRestore)
                    {
                        boom->bUsePawnControlRotation = g_CineCam.bOrigUsePawnControlRotation ? 1 : 0;
                        boom->bInheritPitch = g_CineCam.bOrigInheritPitch ? 1 : 0;
                        boom->bInheritYaw = g_CineCam.bOrigInheritYaw ? 1 : 0;
                        boom->bInheritRoll = g_CineCam.bOrigInheritRoll ? 1 : 0;
                        boom->bAbsoluteRotation = g_CineCam.bOrigAbsoluteRotation ? 1 : 0;
                        boom->bEnableCameraLag = g_CineCam.bOrigEnableCameraLag ? 1 : 0;
                        boom->bEnableCameraRotationLag = g_CineCam.bOrigEnableCameraRotationLag ? 1 : 0;
                        boom->bUseCameraLagSubstepping = g_CineCam.bOrigUseCameraLagSubstepping ? 1 : 0;
                        boom->CameraLagSpeed = g_CineCam.origCameraLagSpeed;
                        boom->CameraRotationLagSpeed = g_CineCam.origCameraRotationLagSpeed;
                        boom->SocketOffset = g_CineCam.origSocketOffset;
                        boom->TargetOffset = g_CineCam.origTargetOffset;
                        prevMarble->_SpringArmRotation = g_CineCam.origSpringArmRotation;
                    }
                    else
                    {
                        // Keep the outgoing marble's boom locked level in world space so it can never
                        // inherit marble roll while APlayerCameraManager blends away from it.
                        boom->bUsePawnControlRotation = 0;
                        boom->bInheritPitch = 0;
                        boom->bInheritYaw = 0;
                        boom->bInheritRoll = 0;
                        boom->bAbsoluteRotation = 1;
                        boom->bEnableCameraRotationLag = 0;
                        ZeroMarbleCameraComponentRoll(prevMarble);
                    }
                }
            }
            g_CineCam.lastBoomMarble.Reset();
            g_CineCam.bSavedBoom = false;
        }

        void ApplyCinematicBoom(SDK::AMarble* marble, bool bAllowRotationLag = true)
        {
            if (!MemoryHelpers::IsValidLiveUObject(marble) ||
                !MemoryHelpers::IsValidLiveUObject(marble->_CameraBoom))
            {
                return;
            }

            SDK::USpringArmComponent* boom = marble->_CameraBoom;
            if (!g_CineCam.bSavedBoom || g_CineCam.lastBoomMarble.GetIfValid() != marble)
            {
                RestoreBoomOnLastMarble(false);
                g_CineCam.bOrigDoCollisionTest = (boom->bDoCollisionTest != 0);
                g_CineCam.bOrigUsePawnControlRotation = (boom->bUsePawnControlRotation != 0);
                g_CineCam.bOrigInheritPitch = (boom->bInheritPitch != 0);
                g_CineCam.bOrigInheritYaw = (boom->bInheritYaw != 0);
                g_CineCam.bOrigInheritRoll = (boom->bInheritRoll != 0);
                g_CineCam.bOrigAbsoluteRotation = (boom->bAbsoluteRotation != 0);
                g_CineCam.bOrigEnableCameraLag = (boom->bEnableCameraLag != 0);
                g_CineCam.bOrigEnableCameraRotationLag = (boom->bEnableCameraRotationLag != 0);
                g_CineCam.bOrigUseCameraLagSubstepping = (boom->bUseCameraLagSubstepping != 0);
                g_CineCam.origCameraLagSpeed = boom->CameraLagSpeed;
                g_CineCam.origCameraRotationLagSpeed = boom->CameraRotationLagSpeed;
                g_CineCam.origSocketOffset = boom->SocketOffset;
                g_CineCam.origTargetOffset = boom->TargetOffset;
                g_CineCam.origSpringArmRotation = marble->_SpringArmRotation;
                g_CineCam.lastBoomMarble.Store(marble);
                g_CineCam.bSavedBoom = true;
            }

            DisableSpringArmCollision(boom);
            boom->bUsePawnControlRotation = 0;
            boom->bInheritPitch = 0;
            boom->bInheritYaw = 0;
            boom->bInheritRoll = 0;
            boom->bAbsoluteRotation = 1;
            boom->bEnableCameraLag = 1;
            boom->CameraLagSpeed = 6.5f;
            boom->bEnableCameraRotationLag = bAllowRotationLag ? 1 : 0;
            boom->CameraRotationLagSpeed = 5.0f;
            boom->bUseCameraLagSubstepping = 1;
            boom->SocketOffset = SDK::FVector{ 0.0, 0.0, kCameraSocketOffsetZ };
            boom->TargetOffset = SDK::FVector{ 0.0, 0.0, kCameraTargetOffsetZ };
            ZeroMarbleCameraComponentRoll(marble);
        }

        void ApplyCineLookPresetSafe(SDK::ECineCameraLookPreset preset, bool bEnableAutoFocus)
        {
            SDK::AMarbleRaceHUDY2* HUD = GetActiveMarbleHUD();
            if (HUD && MemoryHelpers::IsValidLiveUObject(HUD->MarbleRaceWidget))
            {
                HUD->MarbleRaceWidget->ApplyCineCameraLookPreset(preset, bEnableAutoFocus);
            }
        }

        SDK::FVector GetMarbleWorldLocationSafe(SDK::AMarble* marble)
        {
            if (MemoryHelpers::IsValidLiveUObject(marble->PrimitiveRootComponent))
                return marble->PrimitiveRootComponent->K2_GetComponentLocation();
            if (MemoryHelpers::IsValidLiveUObject(marble->_MarbleMesh))
                return marble->_MarbleMesh->K2_GetComponentLocation();
            return marble->K2_GetActorLocation();
        }

        SDK::FVector GetMarbleVelocityRobust(SDK::AMarble* marble, float dt)
        {
            SDK::FVector vel{ 0.0, 0.0, 0.0 };
            if (MemoryHelpers::IsValidLiveUObject(marble->PrimitiveRootComponent))
            {
                vel = marble->PrimitiveRootComponent->GetComponentVelocity();
            }
            if (!std::isfinite(vel.X) || !std::isfinite(vel.Y) || !std::isfinite(vel.Z) ||
                (vel.X * vel.X + vel.Y * vel.Y + vel.Z * vel.Z) < 1.0)
            {
                if (MemoryHelpers::IsValidLiveUObject(marble->_MarbleMesh))
                {
                    vel = marble->_MarbleMesh->GetComponentVelocity();
                }
            }
            if (!std::isfinite(vel.X) || !std::isfinite(vel.Y) || !std::isfinite(vel.Z) ||
                (vel.X * vel.X + vel.Y * vel.Y + vel.Z * vel.Z) < 1.0)
            {
                vel = marble->GetVelocity();
            }

            const SDK::FVector curLoc = GetMarbleWorldLocationSafe(marble);
            const bool bLocFinite = std::isfinite(curLoc.X) && std::isfinite(curLoc.Y) && std::isfinite(curLoc.Z);
            if (g_CineCam.trackedVelocityMarble.GetIfValid() != marble)
            {
                g_CineCam.trackedVelocityMarble.Store(marble);
                g_CineCam.bHasPrevMarbleLoc = bLocFinite;
                g_CineCam.prevMarbleLoc = curLoc;
            }
            else if (bLocFinite)
            {
                if ((!std::isfinite(vel.X) || !std::isfinite(vel.Y) || !std::isfinite(vel.Z) ||
                    (vel.X * vel.X + vel.Y * vel.Y + vel.Z * vel.Z) < 25.0) &&
                    g_CineCam.bHasPrevMarbleLoc && dt > 0.0005f)
                {
                    vel.X = (curLoc.X - g_CineCam.prevMarbleLoc.X) / static_cast<double>(dt);
                    vel.Y = (curLoc.Y - g_CineCam.prevMarbleLoc.Y) / static_cast<double>(dt);
                    vel.Z = (curLoc.Z - g_CineCam.prevMarbleLoc.Z) / static_cast<double>(dt);
                }
                g_CineCam.prevMarbleLoc = curLoc;
                g_CineCam.bHasPrevMarbleLoc = true;
            }

            if (!std::isfinite(vel.X)) vel.X = 0.0;
            if (!std::isfinite(vel.Y)) vel.Y = 0.0;
            if (!std::isfinite(vel.Z)) vel.Z = 0.0;
            return vel;
        }

        SDK::FVector GetMarbleVelocityFast(SDK::AMarble* marble)
        {
            if (!MemoryHelpers::IsValidLiveUObject(marble))
                return SDK::FVector{ 0.0, 0.0, 0.0 };

            if (MemoryHelpers::IsValidLiveUObject(marble->PrimitiveRootComponent))
            {
                const SDK::FVector v = marble->PrimitiveRootComponent->GetComponentVelocity();
                if (std::isfinite(v.X) && std::isfinite(v.Y) && std::isfinite(v.Z) &&
                    (v.X * v.X + v.Y * v.Y + v.Z * v.Z) > 1.0)
                {
                    return v;
                }
            }
            if (MemoryHelpers::IsValidLiveUObject(marble->_MarbleMesh))
            {
                const SDK::FVector v = marble->_MarbleMesh->GetComponentVelocity();
                if (std::isfinite(v.X) && std::isfinite(v.Y) && std::isfinite(v.Z) &&
                    (v.X * v.X + v.Y * v.Y + v.Z * v.Z) > 1.0)
                {
                    return v;
                }
            }
            return marble->GetVelocity();
        }

        bool HasTrackSurfaceBelowPoint(SDK::AMarble* marble, const SDK::FVector& start, double traceDownCm)
        {
            if (!MemoryHelpers::IsValidLiveUObject(marble))
                return false;
            if (!std::isfinite(start.X) || !std::isfinite(start.Y) || !std::isfinite(start.Z))
                return false;

            const SDK::FVector end{ start.X, start.Y, start.Z - traceDownCm };
            const SDK::TArray<SDK::AActor*> emptyIgnore{};
            const SDK::FLinearColor zeroColor{ 0.0f, 0.0f, 0.0f, 0.0f };
            SDK::UClass* marbleClass = SDK::AMarble::StaticClass();
            SDK::UClass* directorClass = SDK::ARaceAutoCameraDirector::StaticClass();
            SDK::UClass* followCamClass = SDK::AFollowCamera::StaticClass();

            double traveled = 0.0;
            for (int hop = 0; hop < 3 && traveled < (traceDownCm - 12.0); ++hop)
            {
                const SDK::FVector segStart{ start.X, start.Y, start.Z - traveled };
                SDK::FHitResult hit{};
                const bool bHit = SDK::UKismetSystemLibrary::LineTraceSingle(
                    marble,
                    segStart,
                    end,
                    SDK::ETraceTypeQuery::TraceTypeQuery1,
                    false,
                    emptyIgnore,
                    SDK::EDrawDebugTrace::None,
                    &hit,
                    true,
                    zeroColor,
                    zeroColor,
                    0.0f);

                if (!bHit || !hit.bBlockingHit)
                    return false;

                SDK::UPrimitiveComponent* hitComp = hit.Component.Get();
                bool bIgnoreHit = false;
                if (MemoryHelpers::IsValidLiveUObject(hitComp))
                {
                    SDK::AActor* hitOwner = hitComp->GetOwner();
                    if (MemoryHelpers::IsValidLiveUObject(hitOwner))
                    {
                        if (hitOwner->bHidden != 0 ||
                            (marbleClass && hitOwner->IsA(marbleClass)) ||
                            (directorClass && hitOwner->IsA(directorClass)) ||
                            (followCamClass && hitOwner->IsA(followCamClass)))
                        {
                            bIgnoreHit = true;
                        }
                    }
                }

                if (!bIgnoreHit)
                    return true;

                const double remDist = traceDownCm - traveled;
                const double hitDist = traveled + static_cast<double>(std::clamp(hit.Time, 0.0f, 1.0f)) * remDist;
                traveled = hitDist + 24.0;
            }
            return false;
        }

        // Detects marbles actively falling off the track into the void so random/automatic
        // camera selection avoids them (explicit player focus can still target them).
        bool IsMarbleFallingOffMap(SDK::AMarble* marble)
        {
            if (!MemoryHelpers::IsValidLiveUObject(marble))
                return true;

            const SDK::FVector vel = GetMarbleVelocityFast(marble);
            if (!std::isfinite(vel.Z) || vel.Z > -350.0)
                return false;

            // 1. Track-geometry off-course check (cheap, catches falls below the lowest route point or far off-track).
            float perpDistM = -1.0f;
            float belowTrackM = 0.0f;
            float belowRouteMinZM = -1000.0f;
            const bool bHasTrackMetrics = Internal::GetMarbleTrackOffCourseMetrics(
                marble, perpDistM, belowTrackM, belowRouteMinZM);
            if (bHasTrackMetrics)
            {
                if (belowRouteMinZM > 12.0f)
                    return true;

                if (perpDistM >= 0.0f && vel.Z < -450.0)
                {
                    if ((belowTrackM > 10.0f && perpDistM > 14.0f) || perpDistM > 32.0f)
                        return true;
                }
            }

            // 2. Downward void raycast when falling at >= 5.5 m/s:
            //    Legitimate drops/ramps/jumps have a track/funnel within 65m below straight down or along the forward arc.
            //    A marble falling off the edge of the map has pure empty void underneath both rays.
            if (vel.Z < -550.0)
            {
                const SDK::FVector loc = GetMarbleWorldLocationSafe(marble);
                if (std::isfinite(loc.X) && std::isfinite(loc.Y) && std::isfinite(loc.Z))
                {
                    constexpr double kVoidTraceDepthCm = 6500.0;
                    if (!HasTrackSurfaceBelowPoint(marble, loc, kVoidTraceDepthCm))
                    {
                        const SDK::FVector forwardArcPos{
                            loc.X + (std::isfinite(vel.X) ? vel.X * 0.45 : 0.0),
                            loc.Y + (std::isfinite(vel.Y) ? vel.Y * 0.45 : 0.0),
                            loc.Z + (std::max)(vel.Z * 0.25, -400.0)
                        };
                        if (!HasTrackSurfaceBelowPoint(marble, forwardArcPos, kVoidTraceDepthCm))
                        {
                            return true;
                        }
                    }
                }
            }

            return false;
        }

        bool IsGhostMarble(SDK::AMarble* marble)
        {
            SDK::UClass* ghostClass = SDK::AGhostMarble::StaticClass();
            return MemoryHelpers::IsValidLiveUObject(marble) && ghostClass && marble->IsA(ghostClass);
        }

        bool IsMarbleDeadOrInvalid(SDK::AMarble* marble)
        {
            SDK::UClass* marbleClass = SDK::AMarble::StaticClass();
            if (!MemoryHelpers::IsValidLiveUObject(marble) || !marbleClass || !marble->IsA(marbleClass))
                return true;

            if (IsGhostMarble(marble))
                return true;

            if (marble->IsActorBeingDestroyed())
                return true;

            if (marble->bHidden != 0)
                return true;

            if (marble->MaxHealth > 0 && marble->CurrentHealth <= 0)
                return true;

            if (MemoryHelpers::IsValidLiveUObject(marble->PlayerState))
            {
                SDK::APawn* psPawn = marble->PlayerState->PawnPrivate;
                if (MemoryHelpers::IsValidLiveUObject(psPawn) && psPawn != static_cast<SDK::APawn*>(marble))
                    return true;

                SDK::UClass* mosPsClass = SDK::AMOSPlayerState::StaticClass();
                if (mosPsClass && marble->PlayerState->IsA(mosPsClass))
                {
                    auto* mosPs = static_cast<SDK::AMOSPlayerState*>(marble->PlayerState);
                    const int tagCount = mosPs->GameplayTags.GameplayTags.Num();
                    for (int i = 0; i < tagCount; ++i)
                    {
                        const std::string tagStr = mosPs->GameplayTags.GameplayTags[i].TagName.ToString();
                        if (ContainsIgnoreCase(tagStr, "eliminat") ||
                            ContainsIgnoreCase(tagStr, "dead") ||
                            ContainsIgnoreCase(tagStr, "death") ||
                            ContainsIgnoreCase(tagStr, "dnf"))
                        {
                            return true;
                        }
                    }
                }
            }

            return false;
        }

        void CollectMarbleNameVariants(SDK::AMarble* marble, std::vector<std::string>& outNames)
        {
            outNames.clear();
            auto addUnique = [&](const std::string& name)
            {
                const std::string trimmed = TrimAsciiWhitespace(name);
                if (trimmed.empty())
                    return;
                for (const auto& existing : outNames)
                {
                    if (EqualsIgnoreCase(existing, trimmed))
                        return;
                }
                outNames.push_back(trimmed);
            };

            addUnique(ExtractMarbleNameUtf8(marble));

            if (MemoryHelpers::IsValidLiveUObject(marble->PlayerState))
            {
                SDK::FString psName = marble->PlayerState->GetPlayerName();
                if (psName.IsValid())
                {
                    const std::wstring wName = psName.ToWString();
                    addUnique(WideToUtf8(wName));
                    addUnique(CleanPlayerNameUtf8(wName));
                }
            }

            if (marble->_Username.IsValid())
            {
                const std::wstring wUser = marble->_Username.ToWString();
                addUnique(WideToUtf8(wUser));
                addUnique(CleanPlayerNameUtf8(wUser));
            }

            if (marble->_Displayname.IsValid())
            {
                const std::wstring wDisp = marble->_Displayname.ToWString();
                addUnique(WideToUtf8(wDisp));
                addUnique(CleanPlayerNameUtf8(wDisp));
            }
        }

        bool IsMarbleFinished(
            SDK::AMarble* marble,
            SDK::AMarbleRaceGameMode* /*gameMode*/,
            SDK::AMarbleRaceGameState* /*gameState*/,
            SDK::AFinishLine* finishLine)
        {
            if (!MemoryHelpers::IsValidLiveUObject(marble))
                return false;

            if (MemoryHelpers::IsValidLiveUObject(finishLine))
            {
                SDK::UClass* bullseyeClass = SDK::ABullseyeFinish::StaticClass();
                if (bullseyeClass && finishLine->IsA(bullseyeClass))
                {
                    auto* bullseye = static_cast<SDK::ABullseyeFinish*>(finishLine);
                    const int finishedCount = bullseye->FinishedMarbles.Num();
                    for (int i = 0; i < finishedCount; ++i)
                    {
                        if (bullseye->FinishedMarbles[i] == marble)
                            return true;
                    }
                }

                const int finishedNamesCount = finishLine->PlayersFinished.Num();
                if (finishedNamesCount > 0)
                {
                    std::vector<std::string> marbleNames;
                    CollectMarbleNameVariants(marble, marbleNames);
                    if (!marbleNames.empty())
                    {
                        for (int i = 0; i < finishedNamesCount; ++i)
                        {
                            const SDK::FString& finishedEntry = finishLine->PlayersFinished[i];
                            if (!finishedEntry.IsValid())
                                continue;

                            const std::wstring wEntry = finishedEntry.ToWString();
                            const std::string rawEntry = TrimAsciiWhitespace(WideToUtf8(wEntry));
                            const std::string cleanEntry = CleanPlayerNameUtf8(wEntry);

                            for (const auto& candidate : marbleNames)
                            {
                                if ((!rawEntry.empty() && EqualsIgnoreCase(rawEntry, candidate)) ||
                                    (!cleanEntry.empty() && EqualsIgnoreCase(cleanEntry, candidate)))
                                {
                                    return true;
                                }
                            }
                        }
                    }
                }
            }

            if (MemoryHelpers::IsValidLiveUObject(marble->PlayerState))
            {
                SDK::UClass* mosPsClass = SDK::AMOSPlayerState::StaticClass();
                if (mosPsClass && marble->PlayerState->IsA(mosPsClass))
                {
                    auto* mosPs = static_cast<SDK::AMOSPlayerState*>(marble->PlayerState);
                    const int tagCount = mosPs->GameplayTags.GameplayTags.Num();
                    for (int i = 0; i < tagCount; ++i)
                    {
                        const std::string tagStr = mosPs->GameplayTags.GameplayTags[i].TagName.ToString();
                        if (ContainsIgnoreCase(tagStr, "finish") || ContainsIgnoreCase(tagStr, "complete"))
                        {
                            return true;
                        }
                    }
                }
            }

            return false;
        }

        std::vector<SDK::AMarble*> CollectAliveUnfinishedMarbles(
            SDK::AMarbleRaceGameMode* gameMode,
            SDK::AMarbleRaceGameState* gameState,
            SDK::AFinishLine* finishLine,
            SDK::AMarble* excludeMarble)
        {
            std::vector<SDK::AMarble*> candidates;
            SDK::UClass* marbleClass = SDK::AMarble::StaticClass();
            if (!marbleClass)
                return candidates;

            std::unordered_set<SDK::AMarble*> seen;
            auto tryAdd = [&](SDK::AMarble* candidate)
            {
                if (!candidate || candidate == excludeMarble)
                    return;
                if (seen.find(candidate) != seen.end())
                    return;
                if (IsMarbleDeadOrInvalid(candidate))
                    return;
                if (IsMarbleFinished(candidate, gameMode, gameState, finishLine))
                    return;
                seen.insert(candidate);
                candidates.push_back(candidate);
            };

            // 1. Primary source: track-based internal placement list (already ordered 1st -> last by remaining track distance).
            InternalPlacementSnapshot snap{};
            if (UpdateInternalPlacementList(&snap, false) && snap.bValid)
            {
                candidates.reserve(snap.Entries.size());
                for (const auto& entry : snap.Entries)
                {
                    if (entry.bFinished || entry.bEliminated)
                        continue;
                    if (MemoryHelpers::IsValidLiveUObject(entry.Marble) && entry.Marble->IsA(marbleClass))
                    {
                        tryAdd(entry.Marble);
                    }
                }
            }

            // 2. Supplement from PlayerArray only if any active marble wasn't captured yet.
            if (MemoryHelpers::IsValidLiveUObject(gameState))
            {
                const int psCount = gameState->PlayerArray.Num();
                for (int i = 0; i < psCount; ++i)
                {
                    SDK::APlayerState* ps = gameState->PlayerArray[i];
                    if (!MemoryHelpers::IsValidLiveUObject(ps))
                        continue;

                    SDK::APawn* pawn = ps->PawnPrivate;
                    if (!MemoryHelpers::IsValidLiveUObject(pawn))
                    {
                        pawn = ps->GetPawn();
                    }

                    if (MemoryHelpers::IsValidLiveUObject(pawn) && pawn->IsA(marbleClass))
                    {
                        tryAdd(static_cast<SDK::AMarble*>(pawn));
                    }
                }
            }

            return candidates;
        }

        SDK::AMarble* GetTrackLeaderMarble(const std::vector<SDK::AMarble*>& aliveMarbles)
        {
            if (aliveMarbles.empty())
                return nullptr;

            // Find the first active unfinished marble from the track-based internal placement list.
            InternalPlacementSnapshot snap{};
            if (UpdateInternalPlacementList(&snap, false) && snap.bValid)
            {
                for (const auto& entry : snap.Entries)
                {
                    if (entry.bFinished || entry.bEliminated || !MemoryHelpers::IsValidLiveUObject(entry.Marble))
                        continue;
                    if (std::find(aliveMarbles.begin(), aliveMarbles.end(), entry.Marble) != aliveMarbles.end())
                    {
                        return entry.Marble;
                    }
                }
            }

            // aliveMarbles is already ordered by track placement from CollectAliveUnfinishedMarbles.
            return aliveMarbles[0];
        }

        float GetMarbleTrackDistanceLeftSafe(SDK::AMarble* marble, float hintTrackLeftM = -1.0f)
        {
            if (hintTrackLeftM >= 0.0f && std::isfinite(hintTrackLeftM))
                return hintTrackLeftM;

            float distM = -1.0f;
            if (MemoryHelpers::IsValidLiveUObject(marble) && GetInternalTrackDistanceLeftMeters(marble, distM) &&
                std::isfinite(distM) && distM >= 0.0f)
            {
                return distM;
            }
            return -1.0f;
        }

        float EstimateMarbleFinishEtaSeconds(SDK::AMarble* marble, float trackLeftM)
        {
            if (trackLeftM < 0.0f || !std::isfinite(trackLeftM))
                return 999.0f;

            if (!MemoryHelpers::IsValidLiveUObject(marble))
                return 0.0f;

            const SDK::FVector vel = GetMarbleVelocityFast(marble);
            const double speedSq = vel.X * vel.X + vel.Y * vel.Y + vel.Z * vel.Z;
            if (!std::isfinite(speedSq) || speedSq <= 250000.0) // <= 5 m/s
                return 999.0f;

            const float speedMps = static_cast<float>(std::sqrt(speedSq) / 100.0);
            if (!std::isfinite(speedMps) || speedMps < 5.0f)
                return 999.0f;

            return trackLeftM / speedMps;
        }

        bool HasSafeFinishRunway(
            SDK::AMarble* marble,
            float trackLeftM,
            float minMeters = kMinSafeFinishRunwayMeters,
            float minEtaSec = kMinSafeFinishEtaSeconds)
        {
            const float resolvedDistM = GetMarbleTrackDistanceLeftSafe(marble, trackLeftM);
            if (resolvedDistM < 0.0f)
                return true;

            if (resolvedDistM < minMeters)
                return false;

            const float etaSec = EstimateMarbleFinishEtaSeconds(marble, resolvedDistM);
            return etaSec >= minEtaSec;
        }

        bool IsMarbleInImminentFinishZone(SDK::AMarble* marble, float trackLeftM = -1.0f)
        {
            const float resolvedDistM = GetMarbleTrackDistanceLeftSafe(marble, trackLeftM);
            if (resolvedDistM < 0.0f)
                return false;

            if (resolvedDistM < kImminentFinishMeters)
                return true;

            return EstimateMarbleFinishEtaSeconds(marble, resolvedDistM) < kImminentFinishEtaSeconds;
        }

        SDK::AMarble* PickBestRunwayCandidate(
            const std::vector<std::pair<SDK::AMarble*, float>>& entries,
            bool bRequireSafeRunwayOnly = false)
        {
            if (entries.empty())
                return nullptr;

            static std::mt19937 rng{ std::random_device{}() };

            // Pass 1: Prefer marbles with full safe finish runway (>= 120m and >= 4.5s ETA).
            std::vector<SDK::AMarble*> safePool;
            safePool.reserve(entries.size());
            for (const auto& kv : entries)
            {
                if (HasSafeFinishRunway(kv.first, kv.second, kMinSafeFinishRunwayMeters, kMinSafeFinishEtaSeconds))
                {
                    safePool.push_back(kv.first);
                }
            }
            if (!safePool.empty())
            {
                std::uniform_int_distribution<size_t> dist(0, safePool.size() - 1);
                return safePool[dist(rng)];
            }

            if (bRequireSafeRunwayOnly)
                return nullptr;

            // Pass 2: Relaxed runway (>= 60m and >= 2.5s ETA).
            std::vector<SDK::AMarble*> relaxedPool;
            relaxedPool.reserve(entries.size());
            for (const auto& kv : entries)
            {
                if (HasSafeFinishRunway(kv.first, kv.second, kRelaxedFinishRunwayMeters, kRelaxedFinishEtaSeconds))
                {
                    relaxedPool.push_back(kv.first);
                }
            }
            if (!relaxedPool.empty())
            {
                std::uniform_int_distribution<size_t> dist(0, relaxedPool.size() - 1);
                return relaxedPool[dist(rng)];
            }

            // Pass 3: Everyone is close to the finish - pick among the furthest-back 25% of remaining racers
            // so we maximize how long the camera can smoothly follow them instead of grabbing a 0m finisher.
            std::vector<std::pair<SDK::AMarble*, float>> sorted = entries;
            std::sort(sorted.begin(), sorted.end(), [](const auto& a, const auto& b) {
                return a.second > b.second;
            });
            const size_t topCount = (std::max)(static_cast<size_t>(1), sorted.size() / 4);
            std::uniform_int_distribution<size_t> dist(0, topCount - 1);
            return sorted[dist(rng)].first;
        }

        bool ProbeCameraSightline(
            SDK::AMarble* marble,
            const SDK::FVector& marbleLoc,
            const SDK::FVector& camPos,
            float* outClearFraction);

        bool CheckSmartCandidateSightline(SDK::AMarble* marble)
        {
            if (!MemoryHelpers::IsValidLiveUObject(marble))
                return false;

            const SDK::FVector loc = GetMarbleWorldLocationSafe(marble);
            if (!std::isfinite(loc.X) || !std::isfinite(loc.Y) || !std::isfinite(loc.Z))
                return false;

            const SDK::FVector vel = GetMarbleVelocityFast(marble);
            const double hSpd = std::sqrt(vel.X * vel.X + vel.Y * vel.Y);
            double backX = -1.0;
            double backY = 0.0;
            if (std::isfinite(hSpd) && hSpd > 40.0)
            {
                backX = -vel.X / hSpd;
                backY = -vel.Y / hSpd;
            }
            const SDK::FVector probeCamPos{
                loc.X + backX * 720.0,
                loc.Y + backY * 720.0,
                loc.Z + 440.0
            };
            return ProbeCameraSightline(marble, loc, probeCamPos, nullptr);
        }

        SmartSelectorContext BuildSmartSelectorContext(
            const InternalPlacementSnapshot& snap,
            SDK::AMarbleRaceGameMode* gameMode,
            SDK::AMarbleRaceGameState* gameState,
            SDK::AFinishLine* finishLine,
            SDK::AMarble* excludeMarble,
            const std::chrono::steady_clock::time_point& now)
        {
            SmartSelectorContext ctx{};
            ctx.Placement = &snap;
            ctx.CurrentMarble = g_CineCam.bUsingNativeDirector
                ? (g_CineCam.bDirectorSpringActive
                    ? g_CineCam.springTargetMarble.GetIfValid()
                    : g_CineCam.lastObservedDirectorMarble.GetIfValid())
                : g_CineCam.followedMarble.GetIfValid();
            ctx.CurrentMarbleName = g_CineCam.bUsingNativeDirector
                ? g_CineCam.lastLoggedViewedPlayer
                : g_CineCam.followedMarbleName;
            ctx.ExcludeMarble = excludeMarble;
            ctx.CurrentRank = g_CineCam.currentPlacementRank;
            ctx.GroupMinRank = g_CineCam.groupMinRank;
            ctx.GroupMaxRank = g_CineCam.groupMaxRank;
            ctx.NearMaxDelta = GetCameraSwitchNearMaxDelta(GetCameraPlacementGroupSize());
            ctx.FinishedCount = MemoryHelpers::IsValidLiveUObject(finishLine)
                ? finishLine->PlayersFinished.Num()
                : snap.FinishedCount;
            ctx.ElapsedRaceSec = g_CineCam.elapsedSec;
            ctx.CurrentDwellSec = (g_CineCam.currentMarbleDwellStart != std::chrono::steady_clock::time_point{})
                ? std::chrono::duration<float>(now - g_CineCam.currentMarbleDwellStart).count()
                : 0.0f;
            ctx.bCooldownReady = (GetRemainingPlayerSwitchDelayMs(now) == 0);
            ctx.bTransitionLockClear = (GetRemainingTransitionLockMs(now) == 0);
            ctx.Now = now;
            ctx.IsMarbleValidForPick = [gameMode, gameState, finishLine](SDK::AMarble* m) -> bool {
                return MemoryHelpers::IsValidLiveUObject(m) &&
                    !IsMarbleDeadOrInvalid(m) &&
                    !IsMarbleFinished(m, gameMode, gameState, finishLine) &&
                    !IsMarbleFallingOffMap(m);
            };
            ctx.IsSightlineClear = [](SDK::AMarble* m) -> bool {
                return CheckSmartCandidateSightline(m);
            };
            return ctx;
        }

        SDK::AMarble* PickRandomAliveMarble(
            SDK::AMarbleRaceGameMode* gameMode,
            SDK::AMarbleRaceGameState* gameState,
            SDK::AFinishLine* finishLine,
            SDK::AMarble* excludeMarble,
            bool bRequireSafeRunwayOnly = false)
        {
            InternalPlacementSnapshot snap{};
            const bool bHasSnap = UpdateInternalPlacementList(&snap, false) && snap.bValid;
            if (bHasSnap && IsSmartCameraSwitchingEnabled())
            {
                const auto now = std::chrono::steady_clock::now();
                const SmartSelectorContext ctx = BuildSmartSelectorContext(snap, gameMode, gameState, finishLine, excludeMarble, now);
                SmartMarblePick pick{};
                const ESmartPickMode pickMode = bRequireSafeRunwayOnly
                    ? ESmartPickMode::DramaSpotlight
                    : ESmartPickMode::RandomWeighted;
                if (SelectSmartWeightedMarble(ctx, pickMode, pick, bRequireSafeRunwayOnly) &&
                    MemoryHelpers::IsValidLiveUObject(pick.Marble))
                {
                    g_CineCam.lastSmartPickSummary = pick.ReasonSummary;
                    return pick.Marble;
                }
            }

            std::vector<std::pair<SDK::AMarble*, float>> candidates;
            if (bHasSnap)
            {
                candidates.reserve(snap.Entries.size());
                for (const auto& entry : snap.Entries)
                {
                    if (entry.bFinished || entry.bEliminated)
                        continue;
                    SDK::AMarble* m = entry.Marble;
                    if (!MemoryHelpers::IsValidLiveUObject(m) || m == excludeMarble)
                        continue;
                    if (IsMarbleDeadOrInvalid(m) || IsMarbleFinished(m, gameMode, gameState, finishLine) || IsMarbleFallingOffMap(m))
                        continue;
                    candidates.emplace_back(m, entry.TrackDistanceLeftMeters);
                }
            }

            if (candidates.empty())
            {
                std::vector<SDK::AMarble*> rawCandidates = CollectAliveUnfinishedMarbles(gameMode, gameState, finishLine, excludeMarble);
                candidates.reserve(rawCandidates.size());
                for (SDK::AMarble* m : rawCandidates)
                {
                    if (!IsMarbleFallingOffMap(m))
                    {
                        candidates.emplace_back(m, GetMarbleTrackDistanceLeftSafe(m));
                    }
                }
            }

            return PickBestRunwayCandidate(candidates, bRequireSafeRunwayOnly);
        }

        SDK::AMarble* PickRandomAliveMarbleInCurrentGroup(
            SDK::AMarbleRaceGameMode* gameMode,
            SDK::AMarbleRaceGameState* gameState,
            SDK::AFinishLine* finishLine,
            SDK::AMarble* excludeMarble,
            bool bFallbackToAnyAlive = true)
        {
            InternalPlacementSnapshot snap{};
            const bool bHasSnap = UpdateInternalPlacementList(&snap, false) && snap.bValid;
            if (bHasSnap && IsSmartCameraSwitchingEnabled())
            {
                const auto now = std::chrono::steady_clock::now();
                const SmartSelectorContext ctx = BuildSmartSelectorContext(snap, gameMode, gameState, finishLine, excludeMarble, now);
                SmartMarblePick pick{};
                if (SelectSmartWeightedMarble(ctx, ESmartPickMode::InGroupPreferred, pick, true) &&
                    MemoryHelpers::IsValidLiveUObject(pick.Marble))
                {
                    g_CineCam.lastSmartPickSummary = pick.ReasonSummary;
                    return pick.Marble;
                }
                if (bFallbackToAnyAlive &&
                    SelectSmartWeightedMarble(ctx, ESmartPickMode::InGroupPreferred, pick, false) &&
                    MemoryHelpers::IsValidLiveUObject(pick.Marble))
                {
                    g_CineCam.lastSmartPickSummary = pick.ReasonSummary;
                    return pick.Marble;
                }
            }

            std::vector<std::pair<SDK::AMarble*, float>> groupCandidates;
            if (bHasSnap && g_CineCam.groupMinRank >= kMinPlacementRank && g_CineCam.groupMaxRank >= g_CineCam.groupMinRank)
            {
                groupCandidates.reserve(64);
                for (const auto& entry : snap.Entries)
                {
                    if (entry.bFinished || entry.bEliminated)
                        continue;
                    if (entry.Rank < g_CineCam.groupMinRank || entry.Rank > g_CineCam.groupMaxRank)
                        continue;
                    SDK::AMarble* m = entry.Marble;
                    if (!MemoryHelpers::IsValidLiveUObject(m) || m == excludeMarble)
                        continue;
                    if (IsMarbleDeadOrInvalid(m) || IsMarbleFinished(m, gameMode, gameState, finishLine) || IsMarbleFallingOffMap(m))
                        continue;
                    groupCandidates.emplace_back(m, entry.TrackDistanceLeftMeters);
                }

                // First prefer a marble inside the current group that has a safe runway to the finish.
                if (SDK::AMarble* safeInGroup = PickBestRunwayCandidate(groupCandidates, true))
                {
                    return safeInGroup;
                }
            }

            // If everyone in the current group is about to finish, escape to a runway-safe marble further back on the track!
            if (bFallbackToAnyAlive)
            {
                if (SDK::AMarble* safeAnywhere = PickRandomAliveMarble(gameMode, gameState, finishLine, excludeMarble, true))
                {
                    return safeAnywhere;
                }
            }

            if (!groupCandidates.empty())
            {
                return PickBestRunwayCandidate(groupCandidates, false);
            }

            if (!bFallbackToAnyAlive)
                return nullptr;

            return PickRandomAliveMarble(gameMode, gameState, finishLine, excludeMarble, false);
        }

        SDK::AMarble* PickRandomAliveMarbleOutsideCurrentGroup(
            SDK::AMarbleRaceGameMode* gameMode,
            SDK::AMarbleRaceGameState* gameState,
            SDK::AFinishLine* finishLine,
            SDK::AMarble* excludeMarble)
        {
            InternalPlacementSnapshot snap{};
            const bool bHasSnap = UpdateInternalPlacementList(&snap, false) && snap.bValid;
            if (bHasSnap && IsSmartCameraSwitchingEnabled())
            {
                const auto now = std::chrono::steady_clock::now();
                const SmartSelectorContext ctx = BuildSmartSelectorContext(snap, gameMode, gameState, finishLine, excludeMarble, now);
                SmartMarblePick pick{};
                if (SelectSmartWeightedMarble(ctx, ESmartPickMode::OutsideGroupEscape, pick, true) &&
                    MemoryHelpers::IsValidLiveUObject(pick.Marble))
                {
                    g_CineCam.lastSmartPickSummary = pick.ReasonSummary;
                    return pick.Marble;
                }
                if (SelectSmartWeightedMarble(ctx, ESmartPickMode::OutsideGroupEscape, pick, false) &&
                    MemoryHelpers::IsValidLiveUObject(pick.Marble))
                {
                    g_CineCam.lastSmartPickSummary = pick.ReasonSummary;
                    return pick.Marble;
                }
            }

            if (bHasSnap)
            {
                std::vector<std::pair<SDK::AMarble*, float>> behindGroupCandidates;
                std::vector<std::pair<SDK::AMarble*, float>> outsideCandidates;
                std::vector<std::pair<SDK::AMarble*, float>> allAliveCandidates;
                behindGroupCandidates.reserve(64);
                outsideCandidates.reserve(64);
                allAliveCandidates.reserve(snap.Entries.size());

                const bool bHasGroup = (g_CineCam.groupMinRank >= kMinPlacementRank &&
                    g_CineCam.groupMaxRank >= g_CineCam.groupMinRank);

                for (const auto& entry : snap.Entries)
                {
                    if (entry.bFinished || entry.bEliminated)
                        continue;
                    SDK::AMarble* m = entry.Marble;
                    if (!MemoryHelpers::IsValidLiveUObject(m) || m == excludeMarble)
                        continue;
                    if (IsMarbleDeadOrInvalid(m) || IsMarbleFinished(m, gameMode, gameState, finishLine) || IsMarbleFallingOffMap(m))
                        continue;

                    allAliveCandidates.emplace_back(m, entry.TrackDistanceLeftMeters);
                    if (bHasGroup)
                    {
                        if (entry.Rank > g_CineCam.groupMaxRank)
                        {
                            behindGroupCandidates.emplace_back(m, entry.TrackDistanceLeftMeters);
                            outsideCandidates.emplace_back(m, entry.TrackDistanceLeftMeters);
                        }
                        else if (entry.Rank < g_CineCam.groupMinRank)
                        {
                            outsideCandidates.emplace_back(m, entry.TrackDistanceLeftMeters);
                        }
                    }
                }

                // Prefer runway-safe racers further back on the track (more runway before finish!).
                if (SDK::AMarble* safeBehind = PickBestRunwayCandidate(behindGroupCandidates, true))
                    return safeBehind;
                if (SDK::AMarble* safeOutside = PickBestRunwayCandidate(outsideCandidates, true))
                    return safeOutside;
                if (SDK::AMarble* anySafe = PickBestRunwayCandidate(allAliveCandidates, true))
                    return anySafe;
                if (SDK::AMarble* bestOutside = PickBestRunwayCandidate(outsideCandidates, false))
                    return bestOutside;
                if (SDK::AMarble* bestAny = PickBestRunwayCandidate(allAliveCandidates, false))
                    return bestAny;
            }

            return PickRandomAliveMarble(gameMode, gameState, finishLine, excludeMarble, false);
        }

        bool MatchesPlayerNameOrBotSuffix(const std::string& finishedEntry, const std::string& playerName)
        {
            if (finishedEntry.empty() || playerName.empty())
                return false;
            if (EqualsIgnoreCase(finishedEntry, playerName))
                return true;

            // Bot marbles often appear as "Xuacowwo" on AMarble and "Xuacowwo380" in PlayersFinished.
            auto isPrefixWithDigits = [](const std::string& longer, const std::string& shorter) -> bool
            {
                if (longer.size() <= shorter.size())
                    return false;
                for (size_t i = 0; i < shorter.size(); ++i)
                {
                    if (std::tolower(static_cast<unsigned char>(longer[i])) !=
                        std::tolower(static_cast<unsigned char>(shorter[i])))
                    {
                        return false;
                    }
                }
                for (size_t i = shorter.size(); i < longer.size(); ++i)
                {
                    if (!std::isdigit(static_cast<unsigned char>(longer[i])))
                        return false;
                }
                return true;
            };

            return isPrefixWithDigits(finishedEntry, playerName) || isPrefixWithDigits(playerName, finishedEntry);
        }

        bool IsPlayerNameInFinishedList(const std::string& playerName, SDK::AFinishLine* finishLine)
        {
            if (playerName.empty())
                return false;

            const InternalPlacementSnapshot& snap = GetInternalPlacementList();
            if (snap.bValid)
            {
                for (const auto& entry : snap.Entries)
                {
                    if (entry.bFinished && MatchesPlayerNameOrBotSuffix(entry.Name, playerName))
                        return true;
                }
            }

            if (MemoryHelpers::IsValidLiveUObject(finishLine))
            {
                const int count = finishLine->PlayersFinished.Num();
                for (int i = 0; i < count; ++i)
                {
                    const SDK::FString& entry = finishLine->PlayersFinished[i];
                    if (!entry.IsValid())
                        continue;
                    const std::wstring wEntry = entry.ToWString();
                    const std::string raw = TrimAsciiWhitespace(WideToUtf8(wEntry));
                    const std::string clean = CleanPlayerNameUtf8(wEntry);
                    if ((!raw.empty() && MatchesPlayerNameOrBotSuffix(raw, playerName)) ||
                        (!clean.empty() && MatchesPlayerNameOrBotSuffix(clean, playerName)))
                    {
                        return true;
                    }
                }
            }
            return false;
        }

        bool WasMarbleLikelyFinished(
            const std::string& playerName,
            SDK::AMarble* marble,
            float lastKnownTrackLeftM,
            SDK::AMarbleRaceGameMode* gameMode,
            SDK::AMarbleRaceGameState* gameState,
            SDK::AFinishLine* finishLine)
        {
            if (IsPlayerNameInFinishedList(playerName, finishLine))
                return true;
            if (MemoryHelpers::IsValidLiveUObject(marble) && IsMarbleFinished(marble, gameMode, gameState, finishLine))
                return true;

            // If the marble was right at the finish line (<= 85m) when it disappeared and the finish count
            // has grown or is non-zero, treat it as a finisher rather than a death.
            if (lastKnownTrackLeftM >= 0.0f && lastKnownTrackLeftM <= 85.0f &&
                MemoryHelpers::IsValidLiveUObject(finishLine) &&
                finishLine->PlayersFinished.Num() > 0 &&
                finishLine->PlayersFinished.Num() >= g_CineCam.lastObservedFinishedCount)
            {
                return true;
            }
            return false;
        }

        void ResetConsecutiveDeathStreak()
        {
            g_CineCam.consecutiveFollowedDeaths = 0;
            g_CineCam.lastCountedDeadMarblePtr = nullptr;
            g_CineCam.lastCountedDeadMarbleName.clear();
        }

        int RecordFocusedMarbleDeath(const SDK::AMarble* deadMarble, const std::string& deadName)
        {
            if ((deadMarble != nullptr && deadMarble == g_CineCam.lastCountedDeadMarblePtr) ||
                (!deadName.empty() && EqualsIgnoreCase(deadName, g_CineCam.lastCountedDeadMarbleName)))
            {
                return g_CineCam.consecutiveFollowedDeaths;
            }

            g_CineCam.lastCountedDeadMarblePtr = deadMarble;
            g_CineCam.lastCountedDeadMarbleName = deadName;
            g_CineCam.consecutiveFollowedDeaths++;
            Logger::Printf("[Camera] Focused marble died (%s) - consecutive death streak: %d/%d\n",
                deadName.empty() ? "<unknown>" : deadName.c_str(),
                g_CineCam.consecutiveFollowedDeaths,
                kConsecutiveDeathsForceOutOfGroup);
            return g_CineCam.consecutiveFollowedDeaths;
        }

        SDK::FVector ComputeSpringArmCameraPos(
            const SDK::FVector& pivot,
            float pitchDeg,
            float yawDeg,
            float armLength,
            double socketOffsetZ)
        {
            constexpr double kDegToRad = 0.017453292519943295;
            const double pitchRad = static_cast<double>(pitchDeg) * kDegToRad;
            const double yawRad = static_cast<double>(yawDeg) * kDegToRad;
            const double cp = std::cos(pitchRad);
            const double sp = std::sin(pitchRad);
            const double cy = std::cos(yawRad);
            const double sy = std::sin(yawRad);

            // UE5 FRotator(Pitch, Yaw, 0) basis: forward = (cp*cy, cp*sy, sp), up = (-sp*cy, -sp*sy, cp)
            const double fx = cp * cy;
            const double fy = cp * sy;
            const double fz = sp;

            const double ux = -sp * cy;
            const double uy = -sp * sy;
            const double uz = cp;

            const double arm = static_cast<double>(armLength);
            return SDK::FVector{
                pivot.X - fx * arm + ux * socketOffsetZ,
                pivot.Y - fy * arm + uy * socketOffsetZ,
                pivot.Z - fz * arm + uz * socketOffsetZ
            };
        }

        bool IsNameTransparentKeyword(const std::string& name)
        {
            if (name.empty())
                return false;
            return ContainsIgnoreCase(name, "glass") ||
                ContainsIgnoreCase(name, "transparent") ||
                ContainsIgnoreCase(name, "translucent") ||
                ContainsIgnoreCase(name, "plexiglass") ||
                ContainsIgnoreCase(name, "acrylic") ||
                ContainsIgnoreCase(name, "seethrough") ||
                ContainsIgnoreCase(name, "see_through") ||
                ContainsIgnoreCase(name, "clear_") ||
                ContainsIgnoreCase(name, "_clear") ||
                ContainsIgnoreCase(name, "crystal") ||
                ContainsIgnoreCase(name, "window") ||
                ContainsIgnoreCase(name, "hologram") ||
                ContainsIgnoreCase(name, "forcefield");
        }

        bool IsMaterialTransparent(SDK::UMaterialInterface* mat)
        {
            if (!MemoryHelpers::IsValidLiveUObject(mat))
                return false;

            auto isBlendTransparent = [](SDK::EBlendMode mode) -> bool
            {
                return mode == SDK::EBlendMode::BLEND_Translucent ||
                    mode == SDK::EBlendMode::BLEND_Additive ||
                    mode == SDK::EBlendMode::BLEND_Modulate ||
                    mode == SDK::EBlendMode::BLEND_AlphaComposite ||
                    mode == SDK::EBlendMode::BLEND_TranslucentColoredTransmittance;
            };

            if (isBlendTransparent(mat->GetBlendMode()))
                return true;

            SDK::UMaterial* baseMat = mat->GetBaseMaterial();
            if (MemoryHelpers::IsValidLiveUObject(baseMat) &&
                static_cast<SDK::UObject*>(baseMat) != static_cast<SDK::UObject*>(mat))
            {
                if (isBlendTransparent(baseMat->GetBlendMode()))
                    return true;
                if (IsNameTransparentKeyword(baseMat->GetName()))
                    return true;
            }

            return IsNameTransparentKeyword(mat->GetName());
        }

        bool IsHitTransparentOrIgnored(const SDK::FHitResult& hit)
        {
            SDK::UPrimitiveComponent* hitComp = hit.Component.Get();
            if (!MemoryHelpers::IsValidLiveUObject(hitComp))
                return false;

            // Hidden/invisible collision volumes do not visually block the camera.
            if (hitComp->bHiddenInGame || !hitComp->IsVisible())
                return true;

            SDK::AActor* hitOwner = hitComp->GetOwner();
            if (MemoryHelpers::IsValidLiveUObject(hitOwner))
            {
                if (hitOwner->bHidden)
                    return true;

                SDK::UClass* marbleClass = SDK::AMarble::StaticClass();
                SDK::UClass* directorClass = SDK::ARaceAutoCameraDirector::StaticClass();
                SDK::UClass* followCamClass = SDK::AFollowCamera::StaticClass();
                if ((marbleClass && hitOwner->IsA(marbleClass)) ||
                    (directorClass && hitOwner->IsA(directorClass)) ||
                    (followCamClass && hitOwner->IsA(followCamClass)))
                {
                    return true;
                }
            }

            // 1. Exact face material lookup when collision provides a valid face index.
            if (hit.FaceIndex >= 0)
            {
                int32_t sectionIndex = 0;
                SDK::UMaterialInterface* faceMat = hitComp->GetMaterialFromCollisionFaceIndex(hit.FaceIndex, &sectionIndex);
                if (MemoryHelpers::IsValidLiveUObject(faceMat))
                {
                    return IsMaterialTransparent(faceMat);
                }
            }

            // 2. Inspect material slots on the hit primitive component (simple collision fallback).
            const int32_t numMats = hitComp->GetNumMaterials();
            if (numMats > 0)
            {
                const int32_t checkCount = (std::min)(numMats, static_cast<int32_t>(6));
                int validMats = 0;
                int transparentMats = 0;
                for (int32_t i = 0; i < checkCount; ++i)
                {
                    SDK::UMaterialInterface* mat = hitComp->GetMaterial(i);
                    if (!MemoryHelpers::IsValidLiveUObject(mat))
                        continue;
                    validMats++;
                    if (IsMaterialTransparent(mat))
                    {
                        transparentMats++;
                    }
                }
                if (validMats > 0 && transparentMats * 2 >= validMats)
                {
                    return true;
                }
            }

            // 3. Name-based glass/translucent fallback on component or owner.
            if (IsNameTransparentKeyword(hitComp->GetName()))
                return true;
            if (MemoryHelpers::IsValidLiveUObject(hitOwner) && IsNameTransparentKeyword(hitOwner->GetName()))
                return true;

            return false;
        }

        // Steps past marbles, camera actors, hidden colliders, and transparent glass/translucent materials
        // to find the first truly opaque obstruction along [start -> end].
        bool TraceFirstOpaqueHit(
            SDK::UObject* worldContext,
            const SDK::FVector& start,
            const SDK::FVector& end,
            float sphereRadius,
            SDK::FHitResult& outHit,
            float* outTotalFraction = nullptr)
        {
            if (outTotalFraction)
                *outTotalFraction = 1.0f;

            if (!MemoryHelpers::IsValidLiveUObject(worldContext))
                return false;

            const double dx = end.X - start.X;
            const double dy = end.Y - start.Y;
            const double dz = end.Z - start.Z;
            const double totalDist = std::sqrt(dx * dx + dy * dy + dz * dz);
            if (!std::isfinite(totalDist) || totalDist < 10.0)
                return false;

            const double invDist = 1.0 / totalDist;
            const SDK::FVector dir{ dx * invDist, dy * invDist, dz * invDist };
            const SDK::TArray<SDK::AActor*> emptyIgnore{};
            const SDK::FLinearColor zeroColor{ 0.0f, 0.0f, 0.0f, 0.0f };

            double traveled = 0.0;
            for (int hop = 0; hop < 4 && traveled < (totalDist - 12.0); ++hop)
            {
                const SDK::FVector segStart{
                    start.X + dir.X * traveled,
                    start.Y + dir.Y * traveled,
                    start.Z + dir.Z * traveled
                };

                SDK::FHitResult hit{};
                bool bHit = false;
                if (sphereRadius > 0.5f)
                {
                    bHit = SDK::UKismetSystemLibrary::SphereTraceSingle(
                        worldContext,
                        segStart,
                        end,
                        sphereRadius,
                        SDK::ETraceTypeQuery::TraceTypeQuery1,
                        false,
                        emptyIgnore,
                        SDK::EDrawDebugTrace::None,
                        &hit,
                        true,
                        zeroColor,
                        zeroColor,
                        0.0f);
                }
                else
                {
                    bHit = SDK::UKismetSystemLibrary::LineTraceSingle(
                        worldContext,
                        segStart,
                        end,
                        SDK::ETraceTypeQuery::TraceTypeQuery1,
                        false,
                        emptyIgnore,
                        SDK::EDrawDebugTrace::None,
                        &hit,
                        true,
                        zeroColor,
                        zeroColor,
                        0.0f);
                }

                if (!bHit || !hit.bBlockingHit)
                    return false;

                const double remDist = totalDist - traveled;
                const double hitAlongTotal = traveled + static_cast<double>(std::clamp(hit.Time, 0.0f, 1.0f)) * remDist;
                const float totalFrac = static_cast<float>(std::clamp(hitAlongTotal / totalDist, 0.0, 1.0));

                if (!IsHitTransparentOrIgnored(hit))
                {
                    outHit = hit;
                    if (outTotalFraction)
                    {
                        *outTotalFraction = totalFrac;
                    }
                    return true;
                }

                // Transparent or ignored element: advance cleanly past this layer and keep checking behind it.
                const double stepPast = (std::max)(22.0, static_cast<double>(sphereRadius) * 2.5);
                traveled = hitAlongTotal + stepPast;
            }

            return false;
        }

        bool ProbeCameraSightline(
            SDK::AMarble* marble,
            const SDK::FVector& marbleLoc,
            const SDK::FVector& camPos,
            float* outClearFraction)
        {
            if (outClearFraction)
                *outClearFraction = 1.0f;

            if (!MemoryHelpers::IsValidLiveUObject(marble))
                return true;

            if (!std::isfinite(marbleLoc.X) || !std::isfinite(marbleLoc.Y) || !std::isfinite(marbleLoc.Z) ||
                !std::isfinite(camPos.X) || !std::isfinite(camPos.Y) || !std::isfinite(camPos.Z))
            {
                return true;
            }

            // Lift the target anchor slightly above the marble center so flat track underneath does not trigger start-penetration.
            const SDK::FVector targetPoint{ marbleLoc.X, marbleLoc.Y, marbleLoc.Z + 24.0 };
            const double dx = camPos.X - targetPoint.X;
            const double dy = camPos.Y - targetPoint.Y;
            const double dz = camPos.Z - targetPoint.Z;
            const double dist = std::sqrt(dx * dx + dy * dy + dz * dz);
            if (!std::isfinite(dist) || dist < 70.0)
                return true;

            const double invDist = 1.0 / dist;
            const SDK::FVector traceStart{
                targetPoint.X + dx * invDist * 36.0,
                targetPoint.Y + dy * invDist * 36.0,
                targetPoint.Z + dz * invDist * 36.0
            };
            // Stop slightly in front of the camera lens so geometry right behind the camera does not trigger false occlusion.
            const double endInset = (std::min)(24.0, (dist - 40.0) * 0.25);
            const SDK::FVector traceEnd{
                camPos.X - dx * invDist * endInset,
                camPos.Y - dy * invDist * endInset,
                camPos.Z - dz * invDist * endInset
            };

            SDK::FHitResult opaqueHit{};
            float clearFrac = 1.0f;
            if (!TraceFirstOpaqueHit(marble, traceStart, traceEnd, 8.0f, opaqueHit, &clearFrac))
                return true;

            // Ignore grazing hits right at the camera lens itself; only real intermediate opaque obstructions block the view.
            if (clearFrac >= 0.94f)
                return true;

            if (outClearFraction)
            {
                *outClearFraction = clearFrac;
            }
            return false;
        }

        // Detects when the camera lens itself is physically colliding with, embedded inside, or pressed directly against
        // a solid opaque map piece (ignores marbles, camera actors, hidden colliders, and transparent glass).
        bool ProbeCameraBodyCollision(
            SDK::UObject* worldContext,
            const SDK::FVector& camPos,
            const SDK::FVector& targetLoc,
            std::string* outHitName,
            SDK::FVector* outHitNormal)
        {
            if (outHitName)
                outHitName->clear();
            if (outHitNormal)
                *outHitNormal = SDK::FVector{ 0.0, 0.0, 1.0 };

            if (!MemoryHelpers::IsValidLiveUObject(worldContext))
                return false;

            if (!std::isfinite(camPos.X) || !std::isfinite(camPos.Y) || !std::isfinite(camPos.Z))
                return false;

            auto describeHit = [](const SDK::FHitResult& hit) -> std::string
            {
                if (SDK::UPrimitiveComponent* comp = hit.Component.Get())
                {
                    if (MemoryHelpers::IsValidLiveUObject(comp))
                    {
                        if (SDK::AActor* owner = comp->GetOwner())
                        {
                            if (MemoryHelpers::IsValidLiveUObject(owner))
                                return owner->GetName() + "." + comp->GetName();
                        }
                        return comp->GetName();
                    }
                }
                return "map_piece";
            };

            // 1. Short vertical sphere sweep centered directly on the camera lens (catches overlap/embedding in map pieces).
            {
                const SDK::TArray<SDK::AActor*> emptyIgnore{};
                const SDK::FLinearColor zeroColor{ 0.0f, 0.0f, 0.0f, 0.0f };
                const SDK::FVector sStart{ camPos.X, camPos.Y, camPos.Z + 8.0 };
                const SDK::FVector sEnd{ camPos.X, camPos.Y, camPos.Z - 8.0 };
                SDK::FHitResult sphereHit{};
                const bool bHit = SDK::UKismetSystemLibrary::SphereTraceSingle(
                    worldContext,
                    sStart,
                    sEnd,
                    34.0f,
                    SDK::ETraceTypeQuery::TraceTypeQuery1,
                    false,
                    emptyIgnore,
                    SDK::EDrawDebugTrace::None,
                    &sphereHit,
                    true,
                    zeroColor,
                    zeroColor,
                    0.0f);

                if (bHit && sphereHit.bBlockingHit && !IsHitTransparentOrIgnored(sphereHit))
                {
                    if (outHitName)
                        *outHitName = describeHit(sphereHit);
                    if (outHitNormal && std::isfinite(sphereHit.ImpactNormal.X) &&
                        std::isfinite(sphereHit.ImpactNormal.Y) && std::isfinite(sphereHit.ImpactNormal.Z))
                    {
                        *outHitNormal = sphereHit.ImpactNormal;
                    }
                    return true;
                }
            }

            // 2. Short 60cm opaque ray from camera lens toward the target marble (catches lens wedged directly against
            //    or inside a single-sided map piece wall that ProbeCameraSightline's 24cm inset/0.94f skip ignores).
            if (std::isfinite(targetLoc.X) && std::isfinite(targetLoc.Y) && std::isfinite(targetLoc.Z))
            {
                const double dx = targetLoc.X - camPos.X;
                const double dy = targetLoc.Y - camPos.Y;
                const double dz = (targetLoc.Z + 24.0) - camPos.Z;
                const double dist = std::sqrt(dx * dx + dy * dy + dz * dz);
                if (std::isfinite(dist) && dist > 80.0)
                {
                    const double probeLen = (std::min)(60.0, dist * 0.35);
                    const double invDist = 1.0 / dist;
                    const SDK::FVector rayEnd{
                        camPos.X + dx * invDist * probeLen,
                        camPos.Y + dy * invDist * probeLen,
                        camPos.Z + dz * invDist * probeLen
                    };
                    SDK::FHitResult nearHit{};
                    if (TraceFirstOpaqueHit(worldContext, camPos, rayEnd, 10.0f, nearHit, nullptr))
                    {
                        if (outHitName)
                            *outHitName = describeHit(nearHit);
                        if (outHitNormal && std::isfinite(nearHit.ImpactNormal.X) &&
                            std::isfinite(nearHit.ImpactNormal.Y) && std::isfinite(nearHit.ImpactNormal.Z))
                        {
                            *outHitNormal = nearHit.ImpactNormal;
                        }
                        return true;
                    }
                }
            }

            return false;
        }

        bool FindBestUnblockedCameraAngle(
            SDK::AMarble* marble,
            const SDK::FVector& marbleLoc,
            const SDK::FVector& pivot,
            float desiredDistance,
            float preferredYaw,
            float preferredPitch,
            float currentYaw,
            float currentPitch,
            double socketOffsetZ,
            float& outYaw,
            float& outPitch,
            float& outDistScale)
        {
            static constexpr float kYawOffsets[] = {
                0.0f, 20.0f, -20.0f, 45.0f, -45.0f, 75.0f, -75.0f, 110.0f, -110.0f, 145.0f, -145.0f, 180.0f
            };
            static constexpr float kCandidatePitches[] = {
                -24.0f, -34.0f, -46.0f, -60.0f, -15.0f, -74.0f
            };
            static constexpr float kDistanceScales[] = {
                1.0f, 0.72f, 0.48f
            };

            bool bFoundClear = false;
            double bestClearScore = 1e30;
            float bestClearYaw = currentYaw;
            float bestClearPitch = currentPitch;
            float bestClearScale = 1.0f;

            float bestFallbackFrac = -1.0f;
            double bestFallbackScore = 1e30;
            float bestFallbackYaw = currentYaw;
            float bestFallbackPitch = -46.0f;
            float bestFallbackScale = 0.48f;

            for (float distScale : kDistanceScales)
            {
                const float armLen = (std::max)(220.0f, desiredDistance * distScale);
                const double distPenalty = (1.0 - static_cast<double>(distScale)) * 32.0;
                for (float candPitch : kCandidatePitches)
                {
                    for (float yawOff : kYawOffsets)
                    {
                        const float candYaw = static_cast<float>(NormalizeAngleDeg(static_cast<double>(preferredYaw) + static_cast<double>(yawOff)));
                        const SDK::FVector candPos = ComputeSpringArmCameraPos(pivot, candPitch, candYaw, armLen, socketOffsetZ);
                        float clearFrac = 1.0f;
                        bool bClear = ProbeCameraSightline(marble, marbleLoc, candPos, &clearFrac);
                        if (bClear && ProbeCameraBodyCollision(marble, candPos, marbleLoc, nullptr, nullptr))
                        {
                            bClear = false;
                            clearFrac = (std::min)(clearFrac, 0.50f);
                        }

                        const double yawDeltaCurrent = std::abs(NormalizeAngleDeg(static_cast<double>(candYaw) - static_cast<double>(currentYaw)));
                        const double pitchDeltaCurrent = std::abs(static_cast<double>(candPitch) - static_cast<double>(currentPitch));
                        const double yawDeltaPref = std::abs(NormalizeAngleDeg(static_cast<double>(candYaw) - static_cast<double>(preferredYaw)));
                        const double pitchDeltaPref = std::abs(static_cast<double>(candPitch) - static_cast<double>(preferredPitch));

                        const double score =
                            yawDeltaCurrent * 1.15 +
                            pitchDeltaCurrent * 1.25 +
                            yawDeltaPref * 0.30 +
                            pitchDeltaPref * 0.45 +
                            distPenalty;

                        if (bClear)
                        {
                            if (!bFoundClear || score < bestClearScore)
                            {
                                bFoundClear = true;
                                bestClearScore = score;
                                bestClearYaw = candYaw;
                                bestClearPitch = candPitch;
                                bestClearScale = distScale;
                            }
                        }
                        else if (!bFoundClear)
                        {
                            if (clearFrac > bestFallbackFrac + 0.04f ||
                                (std::abs(clearFrac - bestFallbackFrac) <= 0.04f && score < bestFallbackScore))
                            {
                                bestFallbackFrac = clearFrac;
                                bestFallbackScore = score;
                                bestFallbackYaw = candYaw;
                                bestFallbackPitch = candPitch;
                                bestFallbackScale = distScale;
                            }
                        }
                    }
                }

                // Prefer keeping the full distance whenever an unblocked angle exists at this scale tier.
                if (bFoundClear)
                    break;
            }

            if (bFoundClear)
            {
                outYaw = bestClearYaw;
                outPitch = bestClearPitch;
                outDistScale = bestClearScale;
                return true;
            }

            outYaw = bestFallbackYaw;
            outPitch = bestFallbackPitch;
            outDistScale = std::clamp(bestFallbackScale * (std::max)(0.35f, bestFallbackFrac * 0.85f), 0.25f, 1.0f);
            return false;
        }

        DirectorSceneMetrics ComputeDirectorSceneMetrics(
            const std::vector<SDK::AMarble*>& aliveMarbles,
            SDK::AMarbleRaceGameMode* gameMode,
            SDK::AFinishLine* finishLine,
            const std::chrono::steady_clock::time_point& now)
        {
            DirectorSceneMetrics m{};
            m.aliveCount = static_cast<int>(aliveMarbles.size());
            if (aliveMarbles.empty())
                return m;

            SDK::AMarble* leader = GetTrackLeaderMarble(aliveMarbles);
            if (!leader)
            {
                leader = aliveMarbles[0];
            }

            SDK::FVector finishPos{};
            const bool bHasFinish = MemoryHelpers::IsValidLiveUObject(finishLine);
            if (bHasFinish)
            {
                finishPos = finishLine->K2_GetActorLocation();
            }

            SDK::FVector leaderLoc = GetMarbleWorldLocationSafe(leader);
            float leaderTrackDistM = -1.0f;
            if (GetInternalTrackDistanceLeftMeters(leader, leaderTrackDistM) && leaderTrackDistM >= 0.0f)
            {
                m.leaderDistToFinishMeters = leaderTrackDistM;
            }
            else if (bHasFinish && std::isfinite(leaderLoc.X) && std::isfinite(finishPos.X))
            {
                const double dx = leaderLoc.X - finishPos.X;
                const double dy = leaderLoc.Y - finishPos.Y;
                const double dz = leaderLoc.Z - finishPos.Z;
                const double dSq = dx * dx + dy * dy + dz * dz;
                if (dSq >= 0.0 && std::isfinite(dSq))
                {
                    m.leaderDistToFinishMeters = static_cast<float>(std::sqrt(dSq) / 100.0);
                }
            }

            const SDK::FVector leaderVel = leader->GetVelocity();
            const double leaderHorizSq = leaderVel.X * leaderVel.X + leaderVel.Y * leaderVel.Y;
            const double leaderSpeedSq = leaderHorizSq + leaderVel.Z * leaderVel.Z;
            if (leaderSpeedSq >= 0.0 && std::isfinite(leaderSpeedSq))
            {
                m.leaderSpeedMps = static_cast<float>(std::sqrt(leaderSpeedSq) / 100.0);
            }

            // Track smoothed heading turn rate (deg/s) so CornerSweep triggers cleanly on curves and spirals.
            if (leaderHorizSq > 10000.0)
            {
                constexpr double kRadToDeg = 57.29577951308232;
                const double moveYaw = std::atan2(leaderVel.Y, leaderVel.X) * kRadToDeg;
                if (g_CineCam.bHasPrevLeaderMoveYaw && g_CineCam.directorLastLeaderYawTime != std::chrono::steady_clock::time_point{})
                {
                    const float yawDt = std::chrono::duration<float>(now - g_CineCam.directorLastLeaderYawTime).count();
                    if (yawDt >= 0.05f && yawDt <= 2.0f)
                    {
                        const float instantRate = static_cast<float>(
                            std::abs(NormalizeAngleDeg(moveYaw - g_CineCam.prevLeaderMoveYawDeg)) / static_cast<double>(yawDt));
                        g_CineCam.smoothedLeaderYawRate = g_CineCam.smoothedLeaderYawRate * 0.55f + (std::min)(instantRate, 240.0f) * 0.45f;
                    }
                }
                g_CineCam.prevLeaderMoveYawDeg = moveYaw;
                g_CineCam.bHasPrevLeaderMoveYaw = true;
                g_CineCam.directorLastLeaderYawTime = now;
            }
            else
            {
                g_CineCam.smoothedLeaderYawRate *= 0.70f;
            }
            m.leaderYawRateDegPerSec = g_CineCam.smoothedLeaderYawRate;

            // Inspect up to 5 alive marbles for pack speed, vertical drop velocity, lead gap, and spread.
            const size_t sampleCount = (std::min)(aliveMarbles.size(), static_cast<size_t>(5));
            double speedSumMps = 0.0;
            float steepestVelZ = 0.0f;
            std::vector<SDK::FVector> sampleLocs;
            sampleLocs.reserve(sampleCount);

            for (size_t i = 0; i < sampleCount; ++i)
            {
                SDK::AMarble* mb = aliveMarbles[i];
                if (!MemoryHelpers::IsValidLiveUObject(mb))
                    continue;
                const SDK::FVector v = mb->GetVelocity();
                const double spdSq = v.X * v.X + v.Y * v.Y + v.Z * v.Z;
                if (spdSq >= 0.0 && std::isfinite(spdSq))
                {
                    speedSumMps += std::sqrt(spdSq) / 100.0;
                }
                if (std::isfinite(v.Z) && static_cast<float>(v.Z) < steepestVelZ)
                {
                    steepestVelZ = static_cast<float>(v.Z);
                }
                const SDK::FVector loc = GetMarbleWorldLocationSafe(mb);
                if (std::isfinite(loc.X) && std::isfinite(loc.Y) && std::isfinite(loc.Z))
                {
                    sampleLocs.push_back(loc);
                }
            }

            if (sampleCount > 0)
            {
                m.packAvgSpeedMps = static_cast<float>(speedSumMps / static_cast<double>(sampleCount));
            }
            m.minVelZ = steepestVelZ;

            if (sampleLocs.size() >= 2)
            {
                double nearestOtherSq = 1e30;
                double maxPairSq = 0.0;
                for (size_t i = 0; i < sampleLocs.size(); ++i)
                {
                    for (size_t j = i + 1; j < sampleLocs.size(); ++j)
                    {
                        const double dx = sampleLocs[i].X - sampleLocs[j].X;
                        const double dy = sampleLocs[i].Y - sampleLocs[j].Y;
                        const double dz = sampleLocs[i].Z - sampleLocs[j].Z;
                        const double dSq = dx * dx + dy * dy + dz * dz;
                        if (dSq > maxPairSq)
                            maxPairSq = dSq;
                        if (i == 0 && dSq < nearestOtherSq)
                            nearestOtherSq = dSq;
                    }
                }
                if (nearestOtherSq < 1e29)
                {
                    m.leadGapMeters = static_cast<float>(std::sqrt(nearestOtherSq) / 100.0);
                }
                if (maxPairSq > 0.0)
                {
                    m.packSpreadMeters = static_cast<float>(std::sqrt(maxPairSq) / 100.0);
                }
            }

            // Prefer track-based gap between the top 2 active racers over straight-line 3D distance.
            const InternalPlacementSnapshot& trackSnap = GetInternalPlacementList();
            if (trackSnap.bValid)
            {
                float firstActiveDist = -1.0f;
                float secondActiveDist = -1.0f;
                for (const auto& entry : trackSnap.Entries)
                {
                    if (entry.bFinished || entry.bEliminated || entry.TrackDistanceLeftMeters < 0.0f)
                        continue;
                    if (firstActiveDist < 0.0f)
                    {
                        firstActiveDist = entry.TrackDistanceLeftMeters;
                    }
                    else
                    {
                        secondActiveDist = entry.TrackDistanceLeftMeters;
                        break;
                    }
                }
                if (firstActiveDist >= 0.0f && secondActiveDist >= 0.0f)
                {
                    m.leadGapMeters = (std::max)(0.0f, secondActiveDist - firstActiveDist);
                }
            }

            m.bIsDropping = (m.minVelZ < -380.0f);
            m.bIsTurningHard = (m.leaderYawRateDegPerSec >= 34.0f && m.leaderSpeedMps >= 3.5f);
            m.bIsCloseBattle = (m.aliveCount >= 2 && m.leadGapMeters >= 0.0f && m.leadGapMeters <= 9.0f);
            m.bIsDensePack = (m.aliveCount >= 3 && m.packSpreadMeters >= 0.0f && m.packSpreadMeters <= 24.0f);
            m.bIsHighSpeed = (m.leaderSpeedMps >= 14.5f);
            m.bIsFinalStretch = (m.leaderDistToFinishMeters >= 0.0f && m.leaderDistToFinishMeters <= 180.0f);
            return m;
        }

        ECinematicDirectorStyle SelectDirectorStyle(
            const DirectorSceneMetrics& m,
            const std::chrono::steady_clock::time_point& now)
        {
            if (g_CineCam.bDirectorInBlockedRecovery)
            {
                return ECinematicDirectorStyle::ClearanceRecovery;
            }

            const float styleDwellSec = (g_CineCam.directorStyleChangedAt != std::chrono::steady_clock::time_point{})
                ? std::chrono::duration<float>(now - g_CineCam.directorStyleChangedAt).count()
                : 99.0f;

            // Hold active style through its transition + minimum settle time so styles never flicker back and forth.
            if (g_CineCam.activeDirectorStyle != ECinematicDirectorStyle::ClearanceRecovery &&
                styleDwellSec < 3.5f)
            {
                return g_CineCam.activeDirectorStyle;
            }

            // Priority overrides for dramatic vertical drops and final sprint (with hysteresis between them).
            if (m.bIsFinalStretch && m.minVelZ > -650.0f)
            {
                return ECinematicDirectorStyle::FinalSprint;
            }
            if (m.bIsDropping)
            {
                return ECinematicDirectorStyle::DropDive;
            }
            if (m.bIsFinalStretch)
            {
                return ECinematicDirectorStyle::FinalSprint;
            }
            if (g_CineCam.elapsedSec < 7.5f)
            {
                return ECinematicDirectorStyle::HighCrane;
            }

            const bool bStrongTrigger = m.bIsCloseBattle || m.bIsTurningHard || m.bIsDensePack;
            const float minDwell = bStrongTrigger ? 4.8f : 6.8f;
            if (g_CineCam.activeDirectorStyle != ECinematicDirectorStyle::ClearanceRecovery &&
                styleDwellSec < minDwell)
            {
                return g_CineCam.activeDirectorStyle;
            }

            // Context-weighted scoring across all regular cinematic angle styles (with rich high-altitude variety).
            struct StyleCandidate
            {
                ECinematicDirectorStyle style;
                float score;
            };

            StyleCandidate candidates[] = {
                { ECinematicDirectorStyle::WideBroadcast,   1.00f },
                { ECinematicDirectorStyle::HighCrane,       1.30f },
                { ECinematicDirectorStyle::SkylineAerial,   1.20f },
                { ECinematicDirectorStyle::TopDownOverview, 1.10f },
                { ECinematicDirectorStyle::HeroLowChase,    0.95f },
                { ECinematicDirectorStyle::CornerSweep,     1.15f },
                { ECinematicDirectorStyle::DuelTight,       0.95f },
                { ECinematicDirectorStyle::PackHeli,        0.85f }
            };

            for (auto& c : candidates)
            {
                switch (c.style)
                {
                case ECinematicDirectorStyle::WideBroadcast:
                    if (m.packSpreadMeters > 34.0f) c.score += 2.2f;
                    if (m.leaderSpeedMps < 5.0f) c.score += 1.5f;
                    if (g_CineCam.activeDirectorStyle == ECinematicDirectorStyle::DuelTight ||
                        g_CineCam.activeDirectorStyle == ECinematicDirectorStyle::HeroLowChase)
                    {
                        c.score += 0.9f;
                    }
                    break;

                case ECinematicDirectorStyle::HighCrane:
                    if (m.leaderSpeedMps >= 6.0f && m.leaderSpeedMps <= 16.0f) c.score += 1.4f;
                    if (m.minVelZ < -140.0f) c.score += 1.5f;
                    if (g_CineCam.activeDirectorStyle == ECinematicDirectorStyle::HeroLowChase ||
                        g_CineCam.activeDirectorStyle == ECinematicDirectorStyle::DuelTight)
                    {
                        c.score += 1.2f;
                    }
                    break;

                case ECinematicDirectorStyle::SkylineAerial:
                    if (m.packSpreadMeters > 26.0f || m.aliveCount >= 3) c.score += 2.0f;
                    if (m.leaderSpeedMps >= 10.0f) c.score += 1.1f;
                    if (m.minVelZ < -160.0f) c.score += 1.3f;
                    break;

                case ECinematicDirectorStyle::TopDownOverview:
                    if (m.leaderYawRateDegPerSec >= 24.0f) c.score += 2.1f;
                    if (m.bIsDensePack) c.score += 2.2f;
                    if (m.leaderSpeedMps < 8.5f) c.score += 1.1f;
                    break;

                case ECinematicDirectorStyle::HeroLowChase:
                    if (m.bIsHighSpeed) c.score += 2.6f;
                    if (m.leaderYawRateDegPerSec < 18.0f && m.leaderSpeedMps >= 8.0f) c.score += 1.3f;
                    if (m.aliveCount <= 2) c.score += 0.5f;
                    break;

                case ECinematicDirectorStyle::CornerSweep:
                    if (m.bIsTurningHard) c.score += 3.1f;
                    else if (m.leaderYawRateDegPerSec >= 18.0f && m.leaderSpeedMps >= 4.0f) c.score += 1.4f;
                    break;

                case ECinematicDirectorStyle::DuelTight:
                    if (m.bIsCloseBattle) c.score += 3.3f;
                    else if (m.aliveCount <= 2 && m.leaderSpeedMps >= 5.0f) c.score += 1.25f;
                    break;

                case ECinematicDirectorStyle::PackHeli:
                    if (m.bIsDensePack) c.score += 3.2f;
                    else if (m.aliveCount >= 3) c.score += 1.4f;
                    else c.score -= 1.2f;
                    break;

                default:
                    break;
                }

                // Encourage lively angle variety rather than repeating the same style indefinitely.
                if (c.style == g_CineCam.activeDirectorStyle)
                {
                    const float stalenessPenalty = 1.7f + (std::max)(0.0f, styleDwellSec - 6.5f) * 0.45f;
                    c.score -= stalenessPenalty;
                }
                else if (c.style == g_CineCam.prevDirectorStyle)
                {
                    c.score -= 1.25f;
                }
            }

            ECinematicDirectorStyle bestStyle = candidates[0].style;
            float bestScore = candidates[0].score;
            for (const auto& c : candidates)
            {
                if (c.score > bestScore)
                {
                    bestScore = c.score;
                    bestStyle = c.style;
                }
            }
            return bestStyle;
        }

        bool TrySeedUnblockedDirectorView(
            SDK::ARaceAutoCameraDirector* director,
            SDK::AMarble* targetMarble,
            const SDK::FVector& currentCamLoc,
            float customDistMult,
            bool& outFoundFullyClear)
        {
            outFoundFullyClear = false;
            if (!MemoryHelpers::IsValidLiveUObject(director) || !MemoryHelpers::IsValidLiveUObject(targetMarble))
                return false;

            const SDK::FVector marbleLoc = GetMarbleWorldLocationSafe(targetMarble);
            if (!std::isfinite(marbleLoc.X) || !std::isfinite(marbleLoc.Y) || !std::isfinite(marbleLoc.Z))
                return false;

            constexpr double kRadToDeg = 57.29577951308232;
            const SDK::FVector vel = targetMarble->GetVelocity();
            float preferredYaw = 0.0f;
            if ((vel.X * vel.X + vel.Y * vel.Y) > 2500.0)
            {
                preferredYaw = static_cast<float>(NormalizeAngleDeg(std::atan2(vel.Y, vel.X) * kRadToDeg));
            }
            else if (std::isfinite(currentCamLoc.X) && std::isfinite(currentCamLoc.Y))
            {
                preferredYaw = static_cast<float>(NormalizeAngleDeg(
                    std::atan2(marbleLoc.Y - currentCamLoc.Y, marbleLoc.X - currentCamLoc.X) * kRadToDeg + 90.0));
            }

            const float curYaw = (std::isfinite(currentCamLoc.X) && std::isfinite(currentCamLoc.Y))
                ? static_cast<float>(NormalizeAngleDeg(std::atan2(marbleLoc.Y - currentCamLoc.Y, marbleLoc.X - currentCamLoc.X) * kRadToDeg))
                : preferredYaw;

            const SDK::FVector pivot{ marbleLoc.X, marbleLoc.Y, marbleLoc.Z + kCameraTargetOffsetZ };
            const float desiredDist = std::clamp(950.0f * customDistMult, 420.0f, 1800.0f);

            float outYaw = preferredYaw;
            float outPitch = -34.0f;
            float outDistScale = 1.0f;
            outFoundFullyClear = FindBestUnblockedCameraAngle(
                targetMarble,
                marbleLoc,
                pivot,
                desiredDist,
                preferredYaw,
                -34.0f,
                curYaw,
                -30.0f,
                kCameraSocketOffsetZ,
                outYaw,
                outPitch,
                outDistScale);

            if (!outFoundFullyClear)
                return false;

            const float armLen = (std::max)(240.0f, desiredDist * outDistScale);
            const SDK::FVector clearPos = ComputeSpringArmCameraPos(pivot, outPitch, outYaw, armLen, kCameraSocketOffsetZ);
            const double lookDx = marbleLoc.X - clearPos.X;
            const double lookDy = marbleLoc.Y - clearPos.Y;
            const double lookDz = (marbleLoc.Z + 20.0) - clearPos.Z;
            const double lookHoriz = std::sqrt(lookDx * lookDx + lookDy * lookDy);
            if (!std::isfinite(lookHoriz) || lookHoriz < 1.0)
                return false;

            SDK::FRotator lookRot{};
            lookRot.Yaw = NormalizeAngleDeg(std::atan2(lookDy, lookDx) * kRadToDeg);
            lookRot.Pitch = std::clamp(std::atan2(lookDz, lookHoriz) * kRadToDeg, -85.0, 20.0);
            lookRot.Roll = 0.0;

            const float seedFov = (director->Settings.Framing.FieldOfView > 20.0f)
                ? director->Settings.Framing.FieldOfView
                : 72.0f;
            director->SeedCameraView(clearPos, lookRot, seedFov);
            return true;
        }

        void StepCriticallyDampedScalar(double& x, double& v, double target, double omega, double dtSec)
        {
            const double diff = x - target;
            const double expTerm = std::exp(-omega * dtSec);
            const double temp = (v + omega * diff) * dtSec;
            v = (v - omega * temp) * expTerm;
            x = target + (diff + temp) * expTerm;
        }

        void StepCriticallyDampedAngleDeg(double& angleDeg, double& velDeg, double targetDeg, double omega, double dtSec)
        {
            const double diff = NormalizeAngleDeg(angleDeg - targetDeg);
            const double expTerm = std::exp(-omega * dtSec);
            const double temp = (velDeg + omega * diff) * dtSec;
            velDeg = (velDeg - omega * temp) * expTerm;
            angleDeg = NormalizeAngleDeg(targetDeg + (diff + temp) * expTerm);
        }

        void ApplyDirectorCameraPose(
            SDK::ARaceAutoCameraDirector* director,
            const SDK::FVector& pos,
            const SDK::FRotator& rot,
            float fov)
        {
            if (!MemoryHelpers::IsValidLiveUObject(director))
                return;

            // ARaceAutoCameraDirector::CalcCamera reads its internal seeded camera view state when actor tick is paused,
            // so SeedCameraView MUST be called alongside updating the actor/camera components.
            director->SeedCameraView(pos, rot, fov);
            SDK::FHitResult sweepHit{};
            director->K2_SetActorLocationAndRotation(pos, rot, false, &sweepHit, true);

            SDK::UCameraComponent* dirCamComp = director->GetDirectorCameraComponent();
            if (MemoryHelpers::IsValidLiveUObject(dirCamComp))
            {
                dirCamComp->K2_SetWorldLocationAndRotation(pos, rot, false, &sweepHit, true);
                dirCamComp->SetFieldOfView(fov);
            }
            if (MemoryHelpers::IsValidLiveUObject(director->CineRenderingComponent) &&
                static_cast<SDK::UObject*>(director->CineRenderingComponent) != static_cast<SDK::UObject*>(dirCamComp))
            {
                director->CineRenderingComponent->K2_SetWorldLocationAndRotation(pos, rot, false, &sweepHit, true);
                director->CineRenderingComponent->SetFieldOfView(fov);
            }
        }

        bool IsVerticalOpaqueWallHit(const SDK::FHitResult& hit)
        {
            if (!std::isfinite(hit.ImpactNormal.X) || !std::isfinite(hit.ImpactNormal.Y) || !std::isfinite(hit.ImpactNormal.Z))
                return false;
            // Require a steep/vertical surface (> ~65 deg from horizontal) so sloped track floors/ramps NEVER count as walls.
            return std::abs(hit.ImpactNormal.Z) < 0.42;
        }

        bool IsOverheadCeilingHit(const SDK::FHitResult& hit)
        {
            if (!std::isfinite(hit.ImpactNormal.X) || !std::isfinite(hit.ImpactNormal.Y) || !std::isfinite(hit.ImpactNormal.Z))
                return false;
            // Require a downward-facing ceiling surface (not a grazing vertical wall or pillar).
            return hit.ImpactNormal.Z < -0.35;
        }

        std::string CollectHitNamesForClassification(const SDK::FHitResult& hit)
        {
            std::string combined;
            if (SDK::UPrimitiveComponent* comp = hit.Component.Get())
            {
                if (MemoryHelpers::IsValidLiveUObject(comp))
                {
                    combined += comp->GetName();
                    if (SDK::AActor* owner = comp->GetOwner())
                    {
                        if (MemoryHelpers::IsValidLiveUObject(owner))
                        {
                            combined += " ";
                            combined += owner->GetName();
                            if (owner->Class)
                            {
                                combined += " ";
                                combined += owner->Class->GetName();
                            }
                        }
                    }
                }
            }
            return combined;
        }

        bool HasAnyKeyword(const std::string& text, const char* const* keywords, size_t count)
        {
            for (size_t i = 0; i < count; ++i)
            {
                if (ContainsIgnoreCase(text, keywords[i]))
                    return true;
            }
            return false;
        }

        // Detects genuine opaque (non-transparent) Funnel/Hopper, Plinko, and Tunnel structures around the leading marble.
        // Uses tall vertical-normal wall probes (+135cm/+210cm/+240cm, well above normal guardrails) and sustained roof checks
        // so normal downhill slopes, guardrails, ramps, arches, bridges, and transparent glass never trigger false positives.
        LocalObstacleInfo DetectLocalObstacle(
            SDK::AMarble* leader,
            const std::vector<SDK::AMarble*>& aliveMarbles,
            const DirectorSceneMetrics& metrics)
        {
            LocalObstacleInfo info{};
            if (!MemoryHelpers::IsValidLiveUObject(leader))
                return info;

            const SDK::FVector loc = GetMarbleWorldLocationSafe(leader);
            if (!std::isfinite(loc.X) || !std::isfinite(loc.Y) || !std::isfinite(loc.Z))
                return info;

            // Compute clamped relative pack offset around the leader so live per-frame updates track leader smoothly.
            SDK::FVector focusSum = loc;
            int focusCount = 1;
            for (SDK::AMarble* m : aliveMarbles)
            {
                if (m == leader || !MemoryHelpers::IsValidLiveUObject(m))
                    continue;
                const SDK::FVector ml = GetMarbleWorldLocationSafe(m);
                if (!std::isfinite(ml.X) || !std::isfinite(ml.Y) || !std::isfinite(ml.Z))
                    continue;
                const double dx = ml.X - loc.X;
                const double dy = ml.Y - loc.Y;
                const double dz = ml.Z - loc.Z;
                if ((dx * dx + dy * dy + dz * dz) <= (850.0 * 850.0))
                {
                    focusSum.X += ml.X;
                    focusSum.Y += ml.Y;
                    focusSum.Z += ml.Z;
                    focusCount++;
                    if (focusCount >= 8)
                        break;
                }
            }
            info.focusCenter = SDK::FVector{
                focusSum.X / static_cast<double>(focusCount),
                focusSum.Y / static_cast<double>(focusCount),
                focusSum.Z / static_cast<double>(focusCount)
            };
            SDK::FVector relPack{
                info.focusCenter.X - loc.X,
                info.focusCenter.Y - loc.Y,
                info.focusCenter.Z - loc.Z
            };
            const double relPackLen = std::sqrt(relPack.X * relPack.X + relPack.Y * relPack.Y + relPack.Z * relPack.Z);
            if (relPackLen > 320.0 && std::isfinite(relPackLen))
            {
                const double s = 320.0 / relPackLen;
                relPack.X *= s;
                relPack.Y *= s;
                relPack.Z *= s;
            }
            info.packOffset = relPack;

            const SDK::FVector vel = leader->GetVelocity();
            const double horizSpeed = std::sqrt(vel.X * vel.X + vel.Y * vel.Y);
            double fwdX = 1.0;
            double fwdY = 0.0;
            if (horizSpeed > 40.0)
            {
                fwdX = vel.X / horizSpeed;
                fwdY = vel.Y / horizSpeed;
            }
            const double rightX = -fwdY;
            const double rightY = fwdX;

            const SDK::FVector origin{ loc.X, loc.Y, loc.Z + 28.0 };
            std::string wallContextNames;
            std::string roofContextNames;

            // 1. Upward opaque ceiling probe (440cm) - require downward-facing roof normal.
            {
                SDK::FHitResult upHit{};
                float upFrac = 1.0f;
                const SDK::FVector upEnd{ origin.X, origin.Y, origin.Z + 440.0 };
                if (TraceFirstOpaqueHit(leader, origin, upEnd, 0.0f, upHit, &upFrac) &&
                    IsOverheadCeilingHit(upHit))
                {
                    info.bHasOpaqueCeiling = true;
                    info.ceilingDist = upFrac * 440.0f;
                    roofContextNames += " " + CollectHitNamesForClassification(upHit);
                }
            }

            // 2. 4 cardinal TALL vertical opaque wall probes lifted +135cm above marble center
            //    (clears standard 40-90cm track guardrails AND rejects sloped downhill floors via normal check!).
            const SDK::FVector tallSideOrigin{ loc.X, loc.Y, loc.Z + 135.0 };
            const double sideDirs[4][2] = {
                { fwdX, fwdY },
                { -fwdX, -fwdY },
                { rightX, rightY },
                { -rightX, -rightY }
            };
            bool tallWallHit[4] = { false, false, false, false };
            float tallWallDist[4] = { 9999.0f, 9999.0f, 9999.0f, 9999.0f };
            SDK::FVector tallWallNormal[4]{};
            constexpr double kTallSideProbeRange = 360.0;

            for (int i = 0; i < 4; ++i)
            {
                SDK::FHitResult sh{};
                float sf = 1.0f;
                const SDK::FVector sEnd{
                    tallSideOrigin.X + sideDirs[i][0] * kTallSideProbeRange,
                    tallSideOrigin.Y + sideDirs[i][1] * kTallSideProbeRange,
                    tallSideOrigin.Z
                };
                if (TraceFirstOpaqueHit(leader, tallSideOrigin, sEnd, 0.0f, sh, &sf) &&
                    IsVerticalOpaqueWallHit(sh))
                {
                    tallWallHit[i] = true;
                    tallWallDist[i] = sf * static_cast<float>(kTallSideProbeRange);
                    tallWallNormal[i] = sh.ImpactNormal;
                    info.opaqueSideHits++;
                    wallContextNames += " " + CollectHitNamesForClassification(sh);
                }
            }

            // Strict, unambiguous obstacle keywords (no generic words like cone/sink/pipe/cave/pegs/bowl).
            static constexpr const char* kFunnelKeywords[] = {
                "funnel", "hopper", "whirlpool", "vortex"
            };
            static constexpr const char* kPlinkoKeywords[] = {
                "plinko", "pachinko", "pegboard"
            };
            static constexpr const char* kTunnelKeywords[] = {
                "tunnel", "culvert", "subway"
            };

            const std::string structureNames = wallContextNames + " " + roofContextNames;
            const bool bNameFunnel = HasAnyKeyword(wallContextNames, kFunnelKeywords, sizeof(kFunnelKeywords) / sizeof(kFunnelKeywords[0]));
            const bool bNamePlinko = HasAnyKeyword(wallContextNames, kPlinkoKeywords, sizeof(kPlinkoKeywords) / sizeof(kPlinkoKeywords[0]));
            const bool bNameTunnel = HasAnyKeyword(structureNames, kTunnelKeywords, sizeof(kTunnelKeywords) / sizeof(kTunnelKeywords[0]));

            // Classify A: Opaque Tunnel (requires LOW sustained overhead roof < 285cm + enclosed tall lateral walls;
            //             filters out thin bridges, arches, sign gantries, and high overpasses).
            if (info.bHasOpaqueCeiling && info.ceilingDist < 285.0f)
            {
                auto hasLowRoofAt = [&](double alongDist) -> bool
                {
                    const SDK::FVector pStart{
                        origin.X + fwdX * alongDist,
                        origin.Y + fwdY * alongDist,
                        origin.Z
                    };
                    const SDK::FVector pEnd{ pStart.X, pStart.Y, pStart.Z + 295.0 };
                    SDK::FHitResult rh{};
                    return TraceFirstOpaqueHit(leader, pStart, pEnd, 0.0f, rh, nullptr) && IsOverheadCeilingHit(rh);
                };

                const bool bSustainedLowRoof = hasLowRoofAt(180.0) || hasLowRoofAt(-110.0);
                const bool bBothTallLateralWalls = tallWallHit[2] && tallWallHit[3] &&
                    tallWallDist[2] < 290.0f && tallWallDist[3] < 290.0f;

                if (bSustainedLowRoof &&
                    (bBothTallLateralWalls || (bNameTunnel && info.opaqueSideHits >= 1 && info.ceilingDist < 250.0f)))
                {
                    const double boreDist = std::clamp(static_cast<double>(info.ceilingDist) * 1.10, 175.0, 290.0);
                    const double boreHeight = std::clamp(static_cast<double>(info.ceilingDist) * 0.42, 42.0, 115.0);
                    const SDK::FVector interiorCand{
                        loc.X - fwdX * boreDist,
                        loc.Y - fwdY * boreDist,
                        loc.Z + boreHeight
                    };
                    if (ProbeCameraSightline(leader, loc, interiorCand, nullptr))
                    {
                        info.kind = ETrackObstacleKind::TunnelInterior;
                        info.debugTag = bNameTunnel ? "tunnel-name-interior" : "tunnel-geom-interior";
                        return info;
                    }

                    // Bore curved/tight: probe ahead along travel to locate the open tunnel exit portal.
                    for (double ahead = 260.0; ahead <= 1650.0; ahead += 200.0)
                    {
                        const SDK::FVector probePt{
                            loc.X + fwdX * ahead,
                            loc.Y + fwdY * ahead,
                            loc.Z + 32.0 - ahead * 0.12
                        };
                        const SDK::FVector probeUp{ probePt.X, probePt.Y, probePt.Z + 380.0 };
                        SDK::FHitResult dummyHit{};
                        if (!TraceFirstOpaqueHit(leader, probePt, probeUp, 0.0f, dummyHit, nullptr))
                        {
                            info.bHasTunnelExit = true;
                            info.tunnelExitPos = probePt;
                            break;
                        }
                    }
                    info.kind = info.bHasTunnelExit ? ETrackObstacleKind::TunnelExit : ETrackObstacleKind::TunnelInterior;
                    info.debugTag = info.bHasTunnelExit ? "tunnel-exit-portal" : "tunnel-tight-bore";
                    return info;
                }
            }

            // Classify B: Opaque Plinko / Vertical Peg Board (open sky, tall vertical opaque back wall up to +240cm,
            //             open opposite face, AND true vertical peg-board descent with LOW horizontal speed).
            if (!info.bHasOpaqueCeiling && info.opaqueSideHits >= 1 && info.opaqueSideHits <= 3)
            {
                const bool bTrueVerticalBounce =
                    (vel.Z < -180.0) &&
                    (horizSpeed < 220.0) &&
                    (std::abs(vel.Z) >= horizSpeed * 1.45);

                int tallBackWallIdx = -1;
                if (bNamePlinko || bTrueVerticalBounce)
                {
                    // Verify at least one wall extends up to +240cm (genuine tall Plinko board, never a rail/curb)
                    // and has an open opposite front face.
                    static constexpr int kOppositeIdx[4] = { 1, 0, 3, 2 };
                    const SDK::FVector highBackOrigin{ loc.X, loc.Y, loc.Z + 240.0 };
                    for (int i = 0; i < 4; ++i)
                    {
                        if (!tallWallHit[i] || tallWallDist[i] > 220.0f)
                            continue;
                        if (tallWallHit[kOppositeIdx[i]])
                            continue;
                        if (std::abs(tallWallNormal[i].Z) >= 0.32)
                            continue;

                        SDK::FHitResult hh{};
                        float hf = 1.0f;
                        const SDK::FVector hEnd{
                            highBackOrigin.X + sideDirs[i][0] * 240.0,
                            highBackOrigin.Y + sideDirs[i][1] * 240.0,
                            highBackOrigin.Z
                        };
                        if (TraceFirstOpaqueHit(leader, highBackOrigin, hEnd, 0.0f, hh, &hf) &&
                            std::abs(hh.ImpactNormal.Z) < 0.32)
                        {
                            tallBackWallIdx = i;
                            break;
                        }
                    }
                }

                if ((bNamePlinko && info.opaqueSideHits >= 1) || (bTrueVerticalBounce && tallBackWallIdx >= 0))
                {
                    // Base open-face direction points outward from the back wall normal (refined by 5 light rays).
                    double baseDirX = fwdX;
                    double baseDirY = fwdY;
                    if (tallBackWallIdx >= 0)
                    {
                        const double nLen = std::sqrt(
                            tallWallNormal[tallBackWallIdx].X * tallWallNormal[tallBackWallIdx].X +
                            tallWallNormal[tallBackWallIdx].Y * tallWallNormal[tallBackWallIdx].Y);
                        if (nLen > 0.25)
                        {
                            baseDirX = tallWallNormal[tallBackWallIdx].X / nLen;
                            baseDirY = tallWallNormal[tallBackWallIdx].Y / nLen;
                        }
                        else
                        {
                            baseDirX = -sideDirs[tallBackWallIdx][0];
                            baseDirY = -sideDirs[tallBackWallIdx][1];
                        }
                    }

                    constexpr double kDegToRad = 0.017453292519943295;
                    constexpr double kRadToDeg = 57.29577951308232;
                    const double baseYawDeg = std::atan2(baseDirY, baseDirX) * kRadToDeg;
                    double bestDirX = baseDirX;
                    double bestDirY = baseDirY;
                    float bestFrac = -1.0f;
                    bool bAnyClear = false;
                    for (double offDeg : { 0.0, -22.0, 22.0, -44.0, 44.0 })
                    {
                        const double rRad = (baseYawDeg + offDeg) * kDegToRad;
                        const double dx = std::cos(rRad);
                        const double dy = std::sin(rRad);
                        const SDK::FVector candCam{
                            loc.X + dx * 860.0,
                            loc.Y + dy * 860.0,
                            loc.Z + 260.0
                        };
                        float cf = 1.0f;
                        const bool bClear = ProbeCameraSightline(leader, loc, candCam, &cf);
                        if (bClear)
                        {
                            bestDirX = dx;
                            bestDirY = dy;
                            bAnyClear = true;
                            break;
                        }
                        if (cf > bestFrac)
                        {
                            bestFrac = cf;
                            bestDirX = dx;
                            bestDirY = dy;
                        }
                    }

                    if (bAnyClear || bestFrac >= 0.65f)
                    {
                        info.kind = ETrackObstacleKind::Plinko;
                        info.bHasOpenFaceDir = true;
                        info.openFaceDir = SDK::FVector{ bestDirX, bestDirY, 0.0 };
                        info.debugTag = bNamePlinko ? "plinko-name" : "plinko-vertical-board";
                        return info;
                    }
                }
            }

            // Classify C: Opaque Funnel / Hopper (open sky + surrounded on ALL 4 sides by tall vertical walls,
            //             OR >= 3 double-height walls while swirling slowly, OR strict funnel/hopper name + >= 2 tall walls).
            if (!info.bHasOpaqueCeiling)
            {
                const bool bAllFourTallWalls = (info.opaqueSideHits >= 4) &&
                    (metrics.leaderSpeedMps < 11.5f || metrics.leaderYawRateDegPerSec >= 60.0f);

                bool bDoubleHeightSwirlBasin = false;
                if (!bAllFourTallWalls &&
                    info.opaqueSideHits >= 3 &&
                    metrics.leaderYawRateDegPerSec >= 75.0f &&
                    metrics.leaderSpeedMps < 9.5f)
                {
                    int highWallCount = 0;
                    const SDK::FVector upperOrigin{ loc.X, loc.Y, loc.Z + 210.0 };
                    for (int i = 0; i < 4; ++i)
                    {
                        if (!tallWallHit[i])
                            continue;
                        SDK::FHitResult uh{};
                        const SDK::FVector uEnd{
                            upperOrigin.X + sideDirs[i][0] * kTallSideProbeRange,
                            upperOrigin.Y + sideDirs[i][1] * kTallSideProbeRange,
                            upperOrigin.Z
                        };
                        if (TraceFirstOpaqueHit(leader, upperOrigin, uEnd, 0.0f, uh, nullptr) &&
                            IsVerticalOpaqueWallHit(uh))
                        {
                            highWallCount++;
                        }
                    }
                    bDoubleHeightSwirlBasin = (highWallCount >= 3);
                }

                if ((bNameFunnel && info.opaqueSideHits >= 2) || bAllFourTallWalls || bDoubleHeightSwirlBasin)
                {
                    info.kind = ETrackObstacleKind::FunnelHopper;
                    info.debugTag = bNameFunnel ? "funnel-name" : (bAllFourTallWalls ? "funnel-4wall-basin" : "funnel-swirl");
                    return info;
                }
            }

            return info;
        }

        // Forward declarations for high-frequency spring stepping and switch logging.
        void StepDirectorSpringFromFastTick();
        void LogCameraPlayerSwitch(
            const std::string& newPlayerName,
            SDK::AMarble* marble,
            const char* contextLabel,
            bool bForceLog = false,
            const SwitchCooldownInfo* switchInfo = nullptr);

        void EnterDirectorSpringOverride(
            SDK::ARaceAutoCameraDirector* director,
            SDK::APlayerController* pc,
            SDK::AMarble* targetMarble,
            ETrackObstacleKind kind,
            float customDistMult,
            const std::chrono::steady_clock::time_point& now,
            const char* reasonTag)
        {
            if (!MemoryHelpers::IsValidLiveUObject(director))
                return;

            if (!g_CineCam.bFastCameraCallbackRegistered)
            {
                GameThreadHook::SetFastCameraTickCallback(&StepDirectorSpringFromFastTick);
                g_CineCam.bFastCameraCallbackRegistered = true;
            }

            g_CineCam.lastDirector.Store(director);
            g_CineCam.springCustomDistMult = customDistMult;

            // Enforce player-switch cooldown & transition lock when selecting/updating springTargetMarble:
            // never switch to a different marble while cooldown is active (even if prevMarble just died/finished,
            // hold the current spring target/pose until cooldown elapses).
            SDK::AMarble* prevMarble = g_CineCam.bDirectorSpringActive
                ? g_CineCam.springTargetMarble.GetIfValid()
                : g_CineCam.lastObservedDirectorMarble.GetIfValid();
            const std::string prevName = MemoryHelpers::IsValidLiveUObject(prevMarble)
                ? ExtractMarbleNameUtf8(prevMarble)
                : g_CineCam.lastLoggedViewedPlayer;

            SDK::AMarble* resolvedTarget = targetMarble;
            if (prevMarble != targetMarble && GetRemainingPlayerSwitchDelayMs(now) > 0)
            {
                if (MemoryHelpers::IsValidLiveUObject(prevMarble))
                {
                    resolvedTarget = prevMarble;
                }
                else if (g_CineCam.bDirectorSpringActive)
                {
                    resolvedTarget = nullptr;
                }
            }

            if (MemoryHelpers::IsValidLiveUObject(resolvedTarget))
            {
                std::string newName = ExtractMarbleNameUtf8(resolvedTarget);
                if (newName.empty())
                {
                    newName = resolvedTarget->GetName();
                }
                const bool bChangedTarget = (prevMarble != resolvedTarget) &&
                    (prevName.empty() || !EqualsIgnoreCase(prevName, newName));
                g_CineCam.springTargetMarble.Store(resolvedTarget);

                const std::string modeLabel = std::string("spring:") + TrackObstacleKindToString(kind);
                if (bChangedTarget)
                {
                    SwitchCooldownInfo switchInfo{};
                    RecordPlayerSwitchAndApplyCooldown(
                        prevMarble,
                        prevName,
                        resolvedTarget,
                        newName,
                        now,
                        900,
                        &switchInfo);
                    LogCameraPlayerSwitch(newName, resolvedTarget, modeLabel.c_str(), false, &switchInfo);
                }
                else
                {
                    SyncPlacementGroupToMarble(resolvedTarget, newName);
                    if (!EqualsIgnoreCase(g_CineCam.lastLoggedViewedPlayer, newName))
                    {
                        LogCameraPlayerSwitch(newName, resolvedTarget, modeLabel.c_str(), false, nullptr);
                    }
                }
            }

            if (!g_CineCam.bDirectorSpringActive)
            {
                SDK::FVector startPos{};
                SDK::FRotator startRot{};
                float startFov = 74.0f;
                SDK::UCameraComponent* dirCamComp = director->GetDirectorCameraComponent();
                if (MemoryHelpers::IsValidLiveUObject(dirCamComp))
                {
                    startPos = dirCamComp->K2_GetComponentLocation();
                    startRot = dirCamComp->K2_GetComponentRotation();
                    if (dirCamComp->FieldOfView > 20.0f && dirCamComp->FieldOfView < 140.0f)
                        startFov = dirCamComp->FieldOfView;
                }
                else if (MemoryHelpers::IsValidLiveUObject(pc) && MemoryHelpers::IsValidLiveUObject(pc->PlayerCameraManager))
                {
                    startPos = pc->PlayerCameraManager->GetCameraLocation();
                    startRot = pc->PlayerCameraManager->GetCameraRotation();
                    const float mgrFov = pc->PlayerCameraManager->GetFOVAngle();
                    if (mgrFov > 20.0f && mgrFov < 140.0f)
                        startFov = mgrFov;
                }

                g_CineCam.bDirectorSpringActive = true;
                g_CineCam.springPos = startPos;
                g_CineCam.springVel = SDK::FVector{ 0.0, 0.0, 0.0 };
                g_CineCam.springTargetPos = startPos;
                g_CineCam.springPackOffset = g_CineCam.lastObstacleInfo.packOffset;
                g_CineCam.springPackOffsetTarget = g_CineCam.lastObstacleInfo.packOffset;
                g_CineCam.springYaw = NormalizeAngleDeg(startRot.Yaw);
                g_CineCam.springYawVel = 0.0;
                g_CineCam.springPitch = std::clamp(NormalizeAngleDeg(startRot.Pitch), -88.0, 25.0);
                g_CineCam.springPitchVel = 0.0;
                g_CineCam.springFov = static_cast<double>(startFov);
                g_CineCam.springFovVel = 0.0;
                g_CineCam.springTargetFov = static_cast<double>(startFov);
                g_CineCam.springOrbitYawDeg = static_cast<float>(NormalizeAngleDeg(startRot.Yaw));
                g_CineCam.springOrbitPitchTarget = -44.0f;
                g_CineCam.springOrbitPitchCurrent = -44.0f;
                g_CineCam.springDynamicArmScale = 1.0f;
                g_CineCam.springTargetArmScale = 1.0f;
                g_CineCam.bHasSpringSmoothedFwd = false;
                g_CineCam.bHasSpringBlockedTarget = false;
                g_CineCam.springLastBlockedSearchTime = {};
                g_CineCam.springLastStepTime = now;
                g_CineCam.directorSpringEnteredAt = now;
                g_CineCam.directorSpringClearSince = {};

                // Pause native director ticking and engage high-resolution render-frame-synced spring pacer.
                director->SetActorTickEnabled(false);
                GameThreadHook::SetFastCameraTickActive(true);
                MarkCameraTransitionStarted(now, 900);
            }

            if (g_CineCam.activeObstacleKind != kind)
            {
                g_CineCam.activeObstacleKind = kind;
                g_CineCam.directorSpringEnteredAt = now;
                g_CineCam.springOrbitPhaseSec = 0.0f;
                g_CineCam.springOrbitDirection = -g_CineCam.springOrbitDirection;
                if (g_CineCam.springOrbitDirection == 0.0f)
                    g_CineCam.springOrbitDirection = 1.0f;
                g_CineCam.springOrbitSpeedDegPerSec = (kind == ETrackObstacleKind::DynamicOrbit) ? 22.0f : 14.0f;
                g_CineCam.springTargetArmScale = 1.0f;
                g_CineCam.bHasPlinkoLockedYaw = false;
                g_CineCam.bHasSpringTunnelExit = false;
                g_CineCam.bHasSpringBlockedTarget = false;
                g_CineCam.springLastBlockedSearchTime = {};
                Logger::Printf("[Camera] Dynamic spring angle -> %s (%s)\n",
                    TrackObstacleKindToString(kind),
                    (reasonTag && *reasonTag) ? reasonTag : "active");
            }
        }

        void ExitDirectorSpringOverride(
            SDK::ARaceAutoCameraDirector* director,
            float customDistMult,
            const std::chrono::steady_clock::time_point& now)
        {
            if (!g_CineCam.bDirectorSpringActive)
                return;

            GameThreadHook::SetFastCameraTickActive(false);

            g_CineCam.lastExitedObstacleKind = g_CineCam.activeObstacleKind;
            g_CineCam.springLastExitTime = now;
            g_CineCam.bDirectorSpringActive = false;
            g_CineCam.activeObstacleKind = ETrackObstacleKind::None;
            g_CineCam.pendingObstacleKind = ETrackObstacleKind::None;
            g_CineCam.pendingObstacleStreak = 0;
            g_CineCam.springTargetMarble.Reset();
            g_CineCam.bHasSpringSmoothedFwd = false;
            g_CineCam.bHasSpringBlockedTarget = false;
            g_CineCam.directorStyleSwitchesSinceOrbit = 0;
            g_CineCam.directorSeedCycle = 0;
            g_CineCam.bHasPlinkoLockedYaw = false;
            g_CineCam.bHasSpringTunnelExit = false;
            g_CineCam.directorSpringClearSince = {};
            g_CineCam.directorBlockedSince = {};
            g_CineCam.directorBlockedReplanCount = 0;
            g_CineCam.bDirectorInBlockedRecovery = false;

            if (MemoryHelpers::IsValidLiveUObject(director))
            {
                SDK::FRotator handoffRot{ g_CineCam.springPitch, g_CineCam.springYaw, 0.0 };
                director->SeedCameraView(g_CineCam.springPos, handoffRot, static_cast<float>(g_CineCam.springFov));
                director->SetActorTickEnabled(true);
                ConfigureDirectorSettings(director, customDistMult, g_CineCam.activeDirectorStyle, true);
                director->ForceReplan();
            }

            g_CineCam.directorStyleChangedAt = now;
            MarkCameraTransitionStarted(now, 1150);
            Logger::Printf("[Camera] Returned smoothly to Broadcast Director (style=%s)\n",
                DirectorStyleToString(g_CineCam.activeDirectorStyle));
        }

        // Runs ONLY on the 150ms watchdog cadence (never per render frame!) to cache sightline arm scales
        // and unblocked escape angles so the per-frame spring step performs ZERO raycasts.
        void UpdateSpringSightlineCache(
            SDK::AMarble* leader,
            const LocalObstacleInfo& obstacle,
            float customDistMult,
            const std::chrono::steady_clock::time_point& now)
        {
            if (!g_CineCam.bDirectorSpringActive || !MemoryHelpers::IsValidLiveUObject(leader))
                return;

            const SDK::FVector leaderLoc = GetMarbleWorldLocationSafe(leader);
            if (!std::isfinite(leaderLoc.X) || !std::isfinite(leaderLoc.Y) || !std::isfinite(leaderLoc.Z))
                return;

            g_CineCam.springTargetMarble.Store(leader);
            g_CineCam.springCustomDistMult = customDistMult;
            g_CineCam.springPackOffsetTarget = obstacle.packOffset;

            constexpr double kDegToRad = 0.017453292519943295;
            constexpr double kRadToDeg = 57.29577951308232;
            const SDK::FVector focusPt{
                leaderLoc.X + g_CineCam.springPackOffset.X,
                leaderLoc.Y + g_CineCam.springPackOffset.Y,
                leaderLoc.Z + g_CineCam.springPackOffset.Z
            };

            const double fwdX = g_CineCam.bHasSpringSmoothedFwd ? g_CineCam.springSmoothedFwdX : 1.0;
            const double fwdY = g_CineCam.bHasSpringSmoothedFwd ? g_CineCam.springSmoothedFwdY : 0.0;

            switch (g_CineCam.activeObstacleKind)
            {
            case ETrackObstacleKind::FunnelHopper:
            {
                const double orbitRad = static_cast<double>(g_CineCam.springOrbitYawDeg) * kDegToRad;
                const double baseHeight = std::clamp(840.0 * static_cast<double>(customDistMult), 540.0, 1450.0);
                const double pitchWave = 0.22 + 0.12 * std::sin(static_cast<double>(g_CineCam.springOrbitPhaseSec) * 0.75);
                const double baseHoriz = baseHeight * pitchWave;
                float chosenScale = 0.58f;
                for (double s : { 1.0, 0.78, 0.58 })
                {
                    const SDK::FVector testPos{
                        focusPt.X - std::cos(orbitRad) * (baseHoriz * s),
                        focusPt.Y - std::sin(orbitRad) * (baseHoriz * s),
                        focusPt.Z + baseHeight * s
                    };
                    if (ProbeCameraSightline(leader, leaderLoc, testPos, nullptr))
                    {
                        chosenScale = static_cast<float>(s);
                        break;
                    }
                }
                g_CineCam.springTargetArmScale = chosenScale;
                break;
            }

            case ETrackObstacleKind::Plinko:
            {
                if (obstacle.bHasOpenFaceDir)
                {
                    const float newYaw = static_cast<float>(NormalizeAngleDeg(
                        std::atan2(obstacle.openFaceDir.Y, obstacle.openFaceDir.X) * kRadToDeg));
                    if (!g_CineCam.bHasPlinkoLockedYaw)
                    {
                        g_CineCam.springPlinkoLockedYawDeg = newYaw;
                        g_CineCam.bHasPlinkoLockedYaw = true;
                    }
                    else
                    {
                        const double delta = NormalizeAngleDeg(static_cast<double>(newYaw) - static_cast<double>(g_CineCam.springPlinkoLockedYawDeg));
                        g_CineCam.springPlinkoLockedYawDeg = static_cast<float>(
                            NormalizeAngleDeg(static_cast<double>(g_CineCam.springPlinkoLockedYawDeg) + delta * 0.25));
                    }
                }
                const double parallaxDeg = std::sin(static_cast<double>(g_CineCam.springOrbitPhaseSec) * 0.70) * 18.0 *
                    static_cast<double>(g_CineCam.springOrbitDirection);
                const double faceRad = NormalizeAngleDeg(static_cast<double>(g_CineCam.springPlinkoLockedYawDeg) + parallaxDeg) * kDegToRad;
                const double baseDist = std::clamp(920.0 * static_cast<double>(customDistMult), 580.0, 1550.0);
                const double baseLift = baseDist * (0.34 + 0.10 * std::cos(static_cast<double>(g_CineCam.springOrbitPhaseSec) * 0.55));
                float chosenScale = 0.56f;
                for (double s : { 1.0, 0.78, 0.56 })
                {
                    const SDK::FVector testPos{
                        focusPt.X + std::cos(faceRad) * (baseDist * s),
                        focusPt.Y + std::sin(faceRad) * (baseDist * s),
                        focusPt.Z + baseLift * s
                    };
                    if (ProbeCameraSightline(leader, leaderLoc, testPos, nullptr))
                    {
                        chosenScale = static_cast<float>(s);
                        break;
                    }
                }
                g_CineCam.springTargetArmScale = chosenScale;
                break;
            }

            case ETrackObstacleKind::TunnelInterior:
            {
                const double safeCeil = (obstacle.bHasOpaqueCeiling && obstacle.ceilingDist > 45.0f)
                    ? static_cast<double>(obstacle.ceilingDist)
                    : 220.0;
                const double liftZ = std::clamp(safeCeil * 0.44, 42.0, 115.0);
                const double maxArm = std::clamp(290.0 * static_cast<double>(customDistMult), 175.0, 420.0);
                float chosenScale = 0.45f;
                for (double s : { 1.0, 0.78, 0.60, 0.45 })
                {
                    const SDK::FVector testPos{
                        leaderLoc.X - fwdX * (maxArm * s),
                        leaderLoc.Y - fwdY * (maxArm * s),
                        leaderLoc.Z + liftZ
                    };
                    if (ProbeCameraSightline(leader, leaderLoc, testPos, nullptr))
                    {
                        chosenScale = static_cast<float>(s);
                        break;
                    }
                }
                g_CineCam.springTargetArmScale = chosenScale;
                break;
            }

            case ETrackObstacleKind::TunnelExit:
            {
                if (obstacle.bHasTunnelExit)
                {
                    g_CineCam.springTunnelExitPos = obstacle.tunnelExitPos;
                    g_CineCam.bHasSpringTunnelExit = true;
                }
                g_CineCam.springTargetArmScale = 1.0f;
                break;
            }

            case ETrackObstacleKind::DynamicOrbit:
            {
                // Light 3-ray clearance check along the current orbital heading (no heavy 216-trace scan!).
                const double basePitch = -40.0 - 15.0 * std::sin(static_cast<double>(g_CineCam.springOrbitPhaseSec) * 0.55);
                const double orbitDist = std::clamp(1380.0 * static_cast<double>(customDistMult), 780.0, 2400.0);
                const SDK::FVector pivot{ focusPt.X, focusPt.Y, focusPt.Z + kCameraTargetOffsetZ };

                float chosenPitch = static_cast<float>(basePitch);
                float chosenScale = 1.0f;
                bool bFound = false;
                const double testPitches[3] = { basePitch, (std::min)(basePitch - 14.0, -56.0), -68.0 };
                for (double tp : testPitches)
                {
                    const SDK::FVector testPos = ComputeSpringArmCameraPos(
                        pivot,
                        static_cast<float>(tp),
                        g_CineCam.springOrbitYawDeg,
                        static_cast<float>(orbitDist),
                        kCameraSocketOffsetZ);
                    if (ProbeCameraSightline(leader, leaderLoc, testPos, nullptr))
                    {
                        chosenPitch = static_cast<float>(tp);
                        chosenScale = 1.0f;
                        bFound = true;
                        break;
                    }
                }
                if (!bFound)
                {
                    chosenPitch = -64.0f;
                    chosenScale = 0.72f;
                }
                g_CineCam.springOrbitPitchTarget = chosenPitch;
                g_CineCam.springTargetArmScale = chosenScale;
                break;
            }

            case ETrackObstacleKind::BlockedSpring:
            {
                // Only run the 360-degree unblocked search on entry OR if the cached angle actually became blocked
                // (rate-limited to at most once every 450ms -> zero GameThread stall, zero discrete jumping!).
                const SDK::FVector pivot{ focusPt.X, focusPt.Y, focusPt.Z + kCameraTargetOffsetZ };
                const float desiredDist = std::clamp(1080.0f * customDistMult, 460.0f, 1950.0f);
                bool bNeedsSearch = !g_CineCam.bHasSpringBlockedTarget;
                if (!bNeedsSearch)
                {
                    const float curArm = (std::max)(240.0f, desiredDist * g_CineCam.springBlockedTargetScale);
                    const SDK::FVector cachedPos = ComputeSpringArmCameraPos(
                        pivot,
                        g_CineCam.springBlockedTargetPitch,
                        g_CineCam.springBlockedTargetYaw,
                        curArm,
                        kCameraSocketOffsetZ);
                    if (!ProbeCameraSightline(leader, leaderLoc, cachedPos, nullptr))
                    {
                        bNeedsSearch = (g_CineCam.springLastBlockedSearchTime == std::chrono::steady_clock::time_point{} ||
                            (now - g_CineCam.springLastBlockedSearchTime) >= std::chrono::milliseconds(450));
                    }
                }

                if (bNeedsSearch)
                {
                    g_CineCam.springLastBlockedSearchTime = now;
                    const float prefYaw = static_cast<float>(NormalizeAngleDeg(std::atan2(fwdY, fwdX) * kRadToDeg));
                    const float prefPitch = obstacle.bHasOpaqueCeiling ? -22.0f : -54.0f;
                    float bestYaw = static_cast<float>(g_CineCam.springYaw);
                    float bestPitch = prefPitch;
                    float bestScale = 1.0f;
                    FindBestUnblockedCameraAngle(
                        leader,
                        leaderLoc,
                        pivot,
                        desiredDist,
                        prefYaw,
                        prefPitch,
                        static_cast<float>(g_CineCam.springYaw),
                        static_cast<float>(g_CineCam.springPitch),
                        kCameraSocketOffsetZ,
                        bestYaw,
                        bestPitch,
                        bestScale);
                    g_CineCam.springBlockedTargetYaw = bestYaw;
                    g_CineCam.springBlockedTargetPitch = bestPitch;
                    g_CineCam.springBlockedTargetScale = bestScale;
                    g_CineCam.bHasSpringBlockedTarget = true;
                }
                break;
            }

            default:
                break;
            }
        }

        // Pure-math, ZERO-raycast per-frame critically-damped spring integrator.
        // Uses LIVE leader marble position every single Unreal render frame (60/120/144/240 FPS) -> zero stutter!
        void ComputeAndStepDirectorSpringCamera(
            SDK::ARaceAutoCameraDirector* director,
            SDK::AMarble* leader,
            float customDistMult,
            float dt)
        {
            if (!MemoryHelpers::IsValidLiveUObject(director) || !MemoryHelpers::IsValidLiveUObject(leader))
                return;

            const SDK::FVector leaderLoc = GetMarbleWorldLocationSafe(leader);
            if (!std::isfinite(leaderLoc.X) || !std::isfinite(leaderLoc.Y) || !std::isfinite(leaderLoc.Z))
                return;

            constexpr double kDegToRad = 0.017453292519943295;
            constexpr double kRadToDeg = 57.29577951308232;

            // Smoothly blend the relative pack offset onto the LIVE leader location so focusPt moves every single frame.
            const double packAlpha = 1.0 - std::exp(-3.2 * static_cast<double>(dt));
            g_CineCam.springPackOffset.X += (g_CineCam.springPackOffsetTarget.X - g_CineCam.springPackOffset.X) * packAlpha;
            g_CineCam.springPackOffset.Y += (g_CineCam.springPackOffsetTarget.Y - g_CineCam.springPackOffset.Y) * packAlpha;
            g_CineCam.springPackOffset.Z += (g_CineCam.springPackOffsetTarget.Z - g_CineCam.springPackOffset.Z) * packAlpha;

            const SDK::FVector focusPt{
                leaderLoc.X + g_CineCam.springPackOffset.X,
                leaderLoc.Y + g_CineCam.springPackOffset.Y,
                leaderLoc.Z + g_CineCam.springPackOffset.Z
            };

            // Smoothly filter marble forward heading so micro-bounces never jerk camera direction.
            const SDK::FVector vel = leader->GetVelocity();
            const double horizSpeed = std::sqrt(vel.X * vel.X + vel.Y * vel.Y);
            if (horizSpeed > 45.0 && std::isfinite(horizSpeed))
            {
                const double rawFwdX = vel.X / horizSpeed;
                const double rawFwdY = vel.Y / horizSpeed;
                if (!g_CineCam.bHasSpringSmoothedFwd)
                {
                    g_CineCam.springSmoothedFwdX = rawFwdX;
                    g_CineCam.springSmoothedFwdY = rawFwdY;
                    g_CineCam.bHasSpringSmoothedFwd = true;
                }
                else
                {
                    const double fwdAlpha = 1.0 - std::exp(-4.5 * static_cast<double>(dt));
                    double nx = g_CineCam.springSmoothedFwdX + (rawFwdX - g_CineCam.springSmoothedFwdX) * fwdAlpha;
                    double ny = g_CineCam.springSmoothedFwdY + (rawFwdY - g_CineCam.springSmoothedFwdY) * fwdAlpha;
                    const double nLen = std::sqrt(nx * nx + ny * ny);
                    if (nLen > 0.01)
                    {
                        g_CineCam.springSmoothedFwdX = nx / nLen;
                        g_CineCam.springSmoothedFwdY = ny / nLen;
                    }
                }
            }
            else if (!g_CineCam.bHasSpringSmoothedFwd)
            {
                g_CineCam.springSmoothedFwdX = std::cos(g_CineCam.springOrbitYawDeg * kDegToRad);
                g_CineCam.springSmoothedFwdY = std::sin(g_CineCam.springOrbitYawDeg * kDegToRad);
                g_CineCam.bHasSpringSmoothedFwd = true;
            }

            const double fwdX = g_CineCam.springSmoothedFwdX;
            const double fwdY = g_CineCam.springSmoothedFwdY;

            // Smoothly interpolate cached arm scale & orbit pitch (computed on 150ms watchdog, zero traces here!).
            const float scaleRate = (g_CineCam.activeObstacleKind == ETrackObstacleKind::TunnelInterior) ? 4.8f : 3.2f;
            const float scaleAlpha = 1.0f - std::exp(-scaleRate * dt);
            g_CineCam.springDynamicArmScale += (g_CineCam.springTargetArmScale - g_CineCam.springDynamicArmScale) * scaleAlpha;
            g_CineCam.springOrbitPitchCurrent += (g_CineCam.springOrbitPitchTarget - g_CineCam.springOrbitPitchCurrent) * scaleAlpha;

            SDK::FVector desiredCamPos = g_CineCam.springPos;
            SDK::FVector desiredLookAt = SDK::FVector{ focusPt.X, focusPt.Y, focusPt.Z + 18.0 };
            double desiredFov = 74.0;
            double posOmega = 5.2;
            double rotOmega = 6.2;

            g_CineCam.springOrbitPhaseSec += dt;

            switch (g_CineCam.activeObstacleKind)
            {
            case ETrackObstacleKind::FunnelHopper:
            {
                // Steep overhead crane looking straight down into the open top of the opaque funnel/hopper
                // with continuous silky orbital rotation and gentle elevation breathing.
                const double orbitRate = static_cast<double>(g_CineCam.springOrbitDirection) * 15.0;
                g_CineCam.springOrbitYawDeg = static_cast<float>(
                    NormalizeAngleDeg(static_cast<double>(g_CineCam.springOrbitYawDeg) + static_cast<double>(dt) * orbitRate));
                const double orbitRad = static_cast<double>(g_CineCam.springOrbitYawDeg) * kDegToRad;
                const double baseHeight = std::clamp(840.0 * static_cast<double>(customDistMult), 540.0, 1450.0);
                const double pitchWave = 0.22 + 0.12 * std::sin(static_cast<double>(g_CineCam.springOrbitPhaseSec) * 0.75);
                const double baseHoriz = baseHeight * pitchWave;
                const double armScale = static_cast<double>(g_CineCam.springDynamicArmScale);

                desiredCamPos = SDK::FVector{
                    focusPt.X - std::cos(orbitRad) * (baseHoriz * armScale),
                    focusPt.Y - std::sin(orbitRad) * (baseHoriz * armScale),
                    focusPt.Z + baseHeight * armScale
                };
                desiredLookAt = SDK::FVector{ focusPt.X, focusPt.Y, focusPt.Z - 20.0 };
                desiredFov = 76.0;
                posOmega = 4.6;
                rotOmega = 5.4;
                break;
            }

            case ETrackObstacleKind::Plinko:
            {
                // Stage-front camera facing perpendicularly into the Plinko board's open face
                // with a smooth parallax arc sweep across the open front.
                const double parallaxDeg = std::sin(static_cast<double>(g_CineCam.springOrbitPhaseSec) * 0.70) * 18.0 *
                    static_cast<double>(g_CineCam.springOrbitDirection);
                const double faceRad = NormalizeAngleDeg(static_cast<double>(g_CineCam.springPlinkoLockedYawDeg) + parallaxDeg) * kDegToRad;
                const double baseDist = std::clamp(920.0 * static_cast<double>(customDistMult), 580.0, 1550.0);
                const double baseLift = baseDist * (0.34 + 0.10 * std::cos(static_cast<double>(g_CineCam.springOrbitPhaseSec) * 0.55));
                const double armScale = static_cast<double>(g_CineCam.springDynamicArmScale);

                desiredCamPos = SDK::FVector{
                    focusPt.X + std::cos(faceRad) * (baseDist * armScale),
                    focusPt.Y + std::sin(faceRad) * (baseDist * armScale),
                    focusPt.Z + baseLift * armScale
                };
                desiredLookAt = SDK::FVector{ focusPt.X, focusPt.Y, focusPt.Z - 55.0 };
                desiredFov = 74.0;
                posOmega = 5.0;
                rotOmega = 5.8;
                break;
            }

            case ETrackObstacleKind::TunnelInterior:
            {
                // Tight, low-pitch axial spring chase directly inside the opaque tunnel bore.
                const double safeCeil = (g_CineCam.lastObstacleInfo.bHasOpaqueCeiling && g_CineCam.lastObstacleInfo.ceilingDist > 45.0f)
                    ? static_cast<double>(g_CineCam.lastObstacleInfo.ceilingDist)
                    : 220.0;
                const double liftZ = std::clamp(safeCeil * 0.44, 42.0, 115.0);
                const double maxArm = std::clamp(290.0 * static_cast<double>(customDistMult), 175.0, 420.0);
                const double arm = maxArm * static_cast<double>(g_CineCam.springDynamicArmScale);

                desiredCamPos = SDK::FVector{
                    leaderLoc.X - fwdX * arm,
                    leaderLoc.Y - fwdY * arm,
                    leaderLoc.Z + liftZ
                };
                desiredLookAt = SDK::FVector{
                    leaderLoc.X + fwdX * 140.0,
                    leaderLoc.Y + fwdY * 140.0,
                    leaderLoc.Z + 18.0
                };
                desiredFov = 82.0;
                posOmega = 7.2;
                rotOmega = 7.0;
                break;
            }

            case ETrackObstacleKind::TunnelExit:
            {
                // Exit-portal shot waiting just outside the opaque tunnel mouth with a smooth dolly-arc sway.
                const SDK::FVector exitPt = g_CineCam.bHasSpringTunnelExit ? g_CineCam.springTunnelExitPos : leaderLoc;
                const double exitBackDist = std::clamp(560.0 * static_cast<double>(customDistMult), 360.0, 900.0);
                const double lateralFrac = 0.28 + 0.18 * std::sin(static_cast<double>(g_CineCam.springOrbitPhaseSec) * 0.85) *
                    static_cast<double>(g_CineCam.springOrbitDirection);
                desiredCamPos = SDK::FVector{
                    exitPt.X + fwdX * exitBackDist + (-fwdY) * (exitBackDist * lateralFrac),
                    exitPt.Y + fwdY * exitBackDist + (fwdX) * (exitBackDist * lateralFrac),
                    exitPt.Z + 260.0 + 45.0 * std::cos(static_cast<double>(g_CineCam.springOrbitPhaseSec) * 0.65)
                };
                desiredLookAt = SDK::FVector{ exitPt.X, exitPt.Y, exitPt.Z + 15.0 };
                desiredFov = 70.0;
                posOmega = 4.4;
                rotOmega = 5.5;
                break;
            }

            case ETrackObstacleKind::DynamicOrbit:
            {
                // Live sweeping high-crane / drone orbital arc around the leader & pack!
                const double orbitRate = static_cast<double>(g_CineCam.springOrbitDirection) *
                    static_cast<double>(g_CineCam.springOrbitSpeedDegPerSec);
                g_CineCam.springOrbitYawDeg = static_cast<float>(
                    NormalizeAngleDeg(static_cast<double>(g_CineCam.springOrbitYawDeg) + static_cast<double>(dt) * orbitRate));

                const double orbitDist = std::clamp(1380.0 * static_cast<double>(customDistMult), 780.0, 2400.0) *
                    static_cast<double>(g_CineCam.springDynamicArmScale);
                const SDK::FVector pivot{ focusPt.X, focusPt.Y, focusPt.Z + kCameraTargetOffsetZ };

                desiredCamPos = ComputeSpringArmCameraPos(
                    pivot,
                    g_CineCam.springOrbitPitchCurrent,
                    g_CineCam.springOrbitYawDeg,
                    (std::max)(420.0f, static_cast<float>(orbitDist)),
                    kCameraSocketOffsetZ);
                desiredLookAt = SDK::FVector{
                    focusPt.X + fwdX * 110.0,
                    focusPt.Y + fwdY * 110.0,
                    focusPt.Z + 12.0
                };
                desiredFov = 74.0 + 4.0 * std::sin(static_cast<double>(g_CineCam.springOrbitPhaseSec) * 0.45);
                posOmega = 4.2;
                rotOmega = 5.2;
                break;
            }

            case ETrackObstacleKind::BlockedSpring:
            default:
            {
                // General opaque occlusion escape: glides smoothly toward the cached clear vantage
                // with gentle continuous rotational sway (zero per-frame raycasts, zero discrete jumping).
                const SDK::FVector pivot{ focusPt.X, focusPt.Y, focusPt.Z + kCameraTargetOffsetZ };
                const double swayDeg = std::sin(static_cast<double>(g_CineCam.springOrbitPhaseSec) * 0.60) * 14.0 *
                    static_cast<double>(g_CineCam.springOrbitDirection);
                const float baseYaw = g_CineCam.bHasSpringBlockedTarget
                    ? g_CineCam.springBlockedTargetYaw
                    : static_cast<float>(g_CineCam.springYaw);
                const float basePitch = g_CineCam.bHasSpringBlockedTarget
                    ? g_CineCam.springBlockedTargetPitch
                    : -50.0f;
                const float baseScale = g_CineCam.bHasSpringBlockedTarget
                    ? g_CineCam.springBlockedTargetScale
                    : 1.0f;
                const float desiredDist = std::clamp(1080.0f * customDistMult, 460.0f, 1950.0f);
                const float armLen = (std::max)(260.0f, desiredDist * baseScale);
                const float targetYawWithSway = static_cast<float>(NormalizeAngleDeg(static_cast<double>(baseYaw) + swayDeg));

                desiredCamPos = ComputeSpringArmCameraPos(pivot, basePitch, targetYawWithSway, armLen, kCameraSocketOffsetZ);
                desiredLookAt = SDK::FVector{ focusPt.X, focusPt.Y, focusPt.Z + 18.0 };
                desiredFov = 74.0;
                posOmega = 4.6;
                rotOmega = 5.4;
                break;
            }
            }

            // Integrate critically-damped 2nd-order position spring (zero snapping, zero overshoot, zero collision snag).
            const double dtD = static_cast<double>(dt);
            StepCriticallyDampedScalar(g_CineCam.springPos.X, g_CineCam.springVel.X, desiredCamPos.X, posOmega, dtD);
            StepCriticallyDampedScalar(g_CineCam.springPos.Y, g_CineCam.springVel.Y, desiredCamPos.Y, posOmega, dtD);
            StepCriticallyDampedScalar(g_CineCam.springPos.Z, g_CineCam.springVel.Z, desiredCamPos.Z, posOmega, dtD);

            // Compute desired look-at rotation from the live spring position toward the focus target.
            const double lookDx = desiredLookAt.X - g_CineCam.springPos.X;
            const double lookDy = desiredLookAt.Y - g_CineCam.springPos.Y;
            const double lookDz = desiredLookAt.Z - g_CineCam.springPos.Z;
            const double lookHoriz = std::sqrt(lookDx * lookDx + lookDy * lookDy);
            double targetYaw = g_CineCam.springYaw;
            double targetPitch = g_CineCam.springPitch;
            if (std::isfinite(lookHoriz) && lookHoriz > 2.0)
            {
                targetYaw = NormalizeAngleDeg(std::atan2(lookDy, lookDx) * kRadToDeg);
                targetPitch = std::clamp(std::atan2(lookDz, lookHoriz) * kRadToDeg, -86.0, 20.0);
            }
            else if (std::isfinite(lookDz))
            {
                targetPitch = (lookDz < 0.0) ? -85.0 : 15.0;
            }

            StepCriticallyDampedAngleDeg(g_CineCam.springYaw, g_CineCam.springYawVel, targetYaw, rotOmega, dtD);
            StepCriticallyDampedScalar(g_CineCam.springPitch, g_CineCam.springPitchVel, targetPitch, rotOmega, dtD);
            g_CineCam.springPitch = std::clamp(g_CineCam.springPitch, -86.0, 20.0);
            StepCriticallyDampedScalar(g_CineCam.springFov, g_CineCam.springFovVel, desiredFov, 4.0, dtD);
            g_CineCam.springFov = std::clamp(g_CineCam.springFov, 50.0, 98.0);

            SDK::FRotator springRot{ g_CineCam.springPitch, g_CineCam.springYaw, 0.0 };
            ApplyDirectorCameraPose(director, g_CineCam.springPos, springRot, static_cast<float>(g_CineCam.springFov));
        }

        void StepDirectorSpringFromFastTick()
        {
            if (!g_CineCam.bActive || !g_CineCam.bUsingNativeDirector || !g_CineCam.bDirectorSpringActive)
            {
                GameThreadHook::SetFastCameraTickActive(false);
                return;
            }

            SDK::ARaceAutoCameraDirector* director = g_CineCam.lastDirector.GetIfValid();
            SDK::AMarble* leader = g_CineCam.springTargetMarble.GetIfValid();
            if (!MemoryHelpers::IsValidLiveUObject(director) ||
                !MemoryHelpers::IsValidLiveUObject(leader) ||
                IsMarbleDeadOrInvalid(leader))
                return;

            const auto now = std::chrono::steady_clock::now();
            float dt = 0.008f;
            if (g_CineCam.springLastStepTime != std::chrono::steady_clock::time_point{})
            {
                dt = std::chrono::duration<float>(now - g_CineCam.springLastStepTime).count();
            }
            if (dt < 0.0015f)
                return;

            g_CineCam.springLastStepTime = now;
            dt = std::clamp(dt, 0.0015f, 0.05f);
            ComputeAndStepDirectorSpringCamera(director, leader, g_CineCam.springCustomDistMult, dt);
        }

        void LogCameraPlayerSwitch(
            const std::string& newPlayerName,
            SDK::AMarble* marble,
            const char* contextLabel,
            bool bForceLog,
            const SwitchCooldownInfo* switchInfo)
        {
            if (newPlayerName.empty())
                return;

            const bool bSamePlayer = EqualsIgnoreCase(g_CineCam.lastLoggedViewedPlayer, newPlayerName);
            if (!bForceLog && bSamePlayer)
                return;

            const std::string prevPlayer = g_CineCam.lastLoggedViewedPlayer;
            g_CineCam.lastLoggedViewedPlayer = newPlayerName;
            g_CineCam.pendingViewedPlayer.clear();
            g_CineCam.pendingViewedPlayerStreak = 0;

            int rank = (switchInfo && switchInfo->NewRank > 0) ? switchInfo->NewRank : 0;
            float trackLeftM = -1.0f;
            const InternalPlacementSnapshot* placementPtr = &GetInternalPlacementList();
            InternalPlacementSnapshot freshPlacement{};
            if (!placementPtr->bValid && UpdateInternalPlacementList(&freshPlacement, false) && freshPlacement.bValid)
            {
                placementPtr = &freshPlacement;
            }
            if (placementPtr->bValid)
            {
                for (const auto& entry : placementPtr->Entries)
                {
                    if ((marble && entry.Marble == marble) || EqualsIgnoreCase(entry.Name, newPlayerName))
                    {
                        if (rank <= 0)
                            rank = entry.Rank;
                        trackLeftM = entry.TrackDistanceLeftMeters;
                        break;
                    }
                }
            }
            if (trackLeftM < 0.0f && MemoryHelpers::IsValidLiveUObject(marble))
            {
                GetInternalTrackDistanceLeftMeters(marble, trackLeftM);
            }

            if (rank >= kMinPlacementRank && (!switchInfo || switchInfo->GroupMin <= 0))
            {
                UpdateDynamicPlacementGroupCenter(rank);
            }

            std::string extra;
            if (contextLabel && *contextLabel)
            {
                extra += contextLabel;
            }
            if (rank > 0)
            {
                if (!extra.empty()) extra += ", ";
                extra += "rank=#" + std::to_string(rank);
            }
            if (switchInfo && switchInfo->PrevRank > 0 && switchInfo->NewRank > 0)
            {
                if (!extra.empty()) extra += ", ";
                extra += "delta=" + std::to_string(switchInfo->Delta);
            }
            const int dispMin = (switchInfo && switchInfo->GroupMin > 0) ? switchInfo->GroupMin : g_CineCam.groupMinRank;
            const int dispMax = (switchInfo && switchInfo->GroupMax > 0) ? switchInfo->GroupMax : g_CineCam.groupMaxRank;
            if (dispMin >= kMinPlacementRank && dispMax >= dispMin)
            {
                if (!extra.empty()) extra += ", ";
                extra += "group=[" + std::to_string(dispMin) + ".." + std::to_string(dispMax) + "]";
            }
            if (switchInfo && switchInfo->CooldownMs >= 0 && switchInfo->TierLabel && *switchInfo->TierLabel)
            {
                char cdBuf[64];
                snprintf(cdBuf, sizeof(cdBuf), "cooldown=%.1fs/%s",
                    static_cast<double>(switchInfo->CooldownMs) / 1000.0,
                    switchInfo->TierLabel);
                if (!extra.empty()) extra += ", ";
                extra += cdBuf;
            }
            if (trackLeftM >= 0.0f)
            {
                char distBuf[32];
                snprintf(distBuf, sizeof(distBuf), "%.0fm left", trackLeftM);
                if (!extra.empty()) extra += ", ";
                extra += distBuf;
            }
            if (!g_CineCam.lastSmartPickSummary.empty())
            {
                if (!extra.empty()) extra += ", ";
                extra += g_CineCam.lastSmartPickSummary;
                g_CineCam.lastSmartPickSummary.clear();
            }
            g_CineCam.currentMarbleDwellStart = std::chrono::steady_clock::now();

            if (!prevPlayer.empty() && !bSamePlayer)
            {
                if (!extra.empty())
                {
                    Logger::Printf("[Camera] Player switch: %s -> %s (%s)\n",
                        prevPlayer.c_str(), newPlayerName.c_str(), extra.c_str());
                }
                else
                {
                    Logger::Printf("[Camera] Player switch: %s -> %s\n",
                        prevPlayer.c_str(), newPlayerName.c_str());
                }
            }
            else
            {
                if (!extra.empty())
                {
                    Logger::Printf("[Camera] Viewing player: %s (%s)\n",
                        newPlayerName.c_str(), extra.c_str());
                }
                else
                {
                    Logger::Printf("[Camera] Viewing player: %s\n",
                        newPlayerName.c_str());
                }
            }
        }

        // Determines which active marble is centered in the Broadcast Director camera's live view ray
        // and logs every time the camera switches to viewing a different player.
        void UpdateBroadcastViewedPlayerLog(
            SDK::ARaceAutoCameraDirector* director,
            SDK::APlayerController* pc,
            const std::vector<SDK::AMarble*>& aliveMarbles,
            const char* modeLabel,
            bool bShotChanged)
        {
            if (aliveMarbles.empty())
                return;

            SDK::FVector camLoc{};
            SDK::FRotator camRot{};
            bool bHasCam = false;

            if (MemoryHelpers::IsValidLiveUObject(director))
            {
                SDK::UCameraComponent* camComp = director->GetDirectorCameraComponent();
                if (MemoryHelpers::IsValidLiveUObject(camComp))
                {
                    camLoc = camComp->K2_GetComponentLocation();
                    camRot = camComp->K2_GetComponentRotation();
                    bHasCam = std::isfinite(camLoc.X) && std::isfinite(camLoc.Y) && std::isfinite(camLoc.Z);
                }
            }
            if (!bHasCam && MemoryHelpers::IsValidLiveUObject(pc) && MemoryHelpers::IsValidLiveUObject(pc->PlayerCameraManager))
            {
                camLoc = pc->PlayerCameraManager->GetCameraLocation();
                camRot = pc->PlayerCameraManager->GetCameraRotation();
                bHasCam = std::isfinite(camLoc.X) && std::isfinite(camLoc.Y) && std::isfinite(camLoc.Z);
            }
            if (!bHasCam)
                return;

            constexpr double kDegToRad = 0.017453292519943295;
            const double pRad = camRot.Pitch * kDegToRad;
            const double yRad = camRot.Yaw * kDegToRad;
            const double fwdX = std::cos(pRad) * std::cos(yRad);
            const double fwdY = std::cos(pRad) * std::sin(yRad);
            const double fwdZ = std::sin(pRad);

            SDK::AMarble* bestMarble = nullptr;
            double bestScore = 1e30;
            SDK::AMarble* wideFallbackMarble = nullptr;
            double wideFallbackScore = 1e30;
            for (SDK::AMarble* m : aliveMarbles)
            {
                if (!MemoryHelpers::IsValidLiveUObject(m))
                    continue;
                const SDK::FVector mLoc = GetMarbleWorldLocationSafe(m);
                if (!std::isfinite(mLoc.X) || !std::isfinite(mLoc.Y) || !std::isfinite(mLoc.Z))
                    continue;

                const double dx = mLoc.X - camLoc.X;
                const double dy = mLoc.Y - camLoc.Y;
                const double dz = mLoc.Z - camLoc.Z;
                const double dist = std::sqrt(dx * dx + dy * dy + dz * dz);
                if (!std::isfinite(dist) || dist < 10.0)
                    continue;

                const double cosAng = (dx * fwdX + dy * fwdY + dz * fwdZ) / dist;
                if (cosAng <= 0.0)
                    continue;

                const double score = (1.0 - cosAng) * 2200.0 + dist * 0.12;
                if (cosAng >= 0.35 && score < bestScore)
                {
                    bestScore = score;
                    bestMarble = m;
                }
                if (score < wideFallbackScore)
                {
                    wideFallbackScore = score;
                    wideFallbackMarble = m;
                }
            }

            if (!bestMarble)
            {
                bestMarble = wideFallbackMarble;
            }
            if (!bestMarble)
                return;

            std::string candName = ExtractMarbleNameUtf8(bestMarble);
            if (candName.empty())
            {
                candName = bestMarble->GetName();
            }
            if (candName.empty())
                return;

            if (EqualsIgnoreCase(candName, g_CineCam.lastLoggedViewedPlayer))
            {
                g_CineCam.pendingViewedPlayer.clear();
                g_CineCam.pendingViewedPlayerStreak = 0;
                g_CineCam.lastObservedDirectorMarble.Store(bestMarble);
                SyncPlacementGroupToMarble(bestMarble, candName);
                return;
            }

            if (EqualsIgnoreCase(candName, g_CineCam.pendingViewedPlayer))
            {
                g_CineCam.pendingViewedPlayerStreak++;
            }
            else
            {
                g_CineCam.pendingViewedPlayer = candName;
                g_CineCam.pendingViewedPlayerStreak = 1;
            }

            // Never suppress player-switch logs with cooldown/debounce gates:
            // log immediately on initial view, on a director shot change, or after 2 ticks (~300ms) of focus.
            const auto now = std::chrono::steady_clock::now();
            const bool bInitialView = g_CineCam.lastLoggedViewedPlayer.empty();

            if (bInitialView || bShotChanged || g_CineCam.pendingViewedPlayerStreak >= 2)
            {
                SDK::AMarble* prevObsMarble = g_CineCam.lastObservedDirectorMarble.GetIfValid();
                const std::string prevObsName = MemoryHelpers::IsValidLiveUObject(prevObsMarble)
                    ? ExtractMarbleNameUtf8(prevObsMarble)
                    : g_CineCam.lastLoggedViewedPlayer;

                g_CineCam.lastPassiveDirectorSwitchLogTime = now;
                g_CineCam.lastObservedDirectorMarble.Store(bestMarble);

                SwitchCooldownInfo obsSwitchInfo{};
                bool bHasSwitchInfo = false;
                if (!bInitialView)
                {
                    if (GetRemainingPlayerSwitchDelayMs(now) == 0)
                    {
                        RecordPlayerSwitchAndApplyCooldown(
                            prevObsMarble,
                            prevObsName,
                            bestMarble,
                            candName,
                            now,
                            0,
                            &obsSwitchInfo);
                        bHasSwitchInfo = true;
                    }
                    else
                    {
                        // Do not overwrite an active longer cooldown, but still populate rank/delta/group for the log.
                        const int prevRank = ResolveMarblePlacementRank(prevObsMarble, prevObsName);
                        const int newRank = ResolveMarblePlacementRank(bestMarble, candName);
                        if (newRank >= kMinPlacementRank)
                        {
                            UpdateDynamicPlacementGroupCenter(newRank);
                        }
                        obsSwitchInfo.PrevRank = prevRank;
                        obsSwitchInfo.NewRank = newRank;
                        obsSwitchInfo.Delta = (prevRank > 0 && newRank > 0) ? std::abs(newRank - prevRank) : 0;
                        obsSwitchInfo.GroupMin = g_CineCam.groupMinRank;
                        obsSwitchInfo.GroupMax = g_CineCam.groupMaxRank;
                        obsSwitchInfo.CooldownMs = -1;
                        bHasSwitchInfo = true;
                    }
                }
                else
                {
                    SyncPlacementGroupToMarble(bestMarble, candName);
                }

                std::string label = "director";
                if (modeLabel && *modeLabel)
                {
                    label += ":";
                    label += modeLabel;
                }
                LogCameraPlayerSwitch(
                    candName,
                    bestMarble,
                    label.c_str(),
                    false,
                    bHasSwitchInfo ? &obsSwitchInfo : nullptr);
            }
        }

        void CaptureLevelSeedYawPitch(SDK::APlayerController* pc, float& outYaw, float& outPitch)
        {
            outYaw = std::isfinite(g_CineCam.currentYaw) ? g_CineCam.currentYaw : -113.0f;
            outPitch = std::isfinite(g_CineCam.currentPitch) ? std::clamp(g_CineCam.currentPitch, -85.0f, -10.0f) : -26.0f;

            if (MemoryHelpers::IsValidLiveUObject(pc) && MemoryHelpers::IsValidLiveUObject(pc->PlayerCameraManager))
            {
                const SDK::FRotator camRot = pc->PlayerCameraManager->GetCameraRotation();
                if (std::isfinite(camRot.Yaw) && std::isfinite(camRot.Pitch))
                {
                    outYaw = static_cast<float>(NormalizeAngleDeg(camRot.Yaw));
                    outPitch = static_cast<float>(std::clamp(NormalizeAngleDeg(camRot.Pitch), -85.0, -10.0));
                    return;
                }
            }

            if (MemoryHelpers::IsValidLiveUObject(pc))
            {
                const SDK::FRotator ctrlRot = pc->GetControlRotation();
                if (std::isfinite(ctrlRot.Yaw) && std::isfinite(ctrlRot.Pitch))
                {
                    outYaw = static_cast<float>(NormalizeAngleDeg(ctrlRot.Yaw));
                    outPitch = static_cast<float>(std::clamp(NormalizeAngleDeg(ctrlRot.Pitch), -85.0, -10.0));
                }
            }
        }

        void SeedChaseFromMarbleOrController(SDK::APlayerController* pc, SDK::AMarble* marble)
        {
            float seedYaw = g_CineCam.currentYaw;
            float seedPitch = g_CineCam.currentPitch;
            CaptureLevelSeedYawPitch(pc, seedYaw, seedPitch);
            g_CineCam.currentYaw = seedYaw;
            g_CineCam.currentPitch = seedPitch;

            if (marble && MemoryHelpers::IsValidLiveUObject(marble->_CameraBoom))
            {
                const float armLen = marble->_CameraBoom->TargetArmLength;
                if (std::isfinite(armLen) && armLen >= 150.0f && armLen <= 6000.0f)
                {
                    g_CineCam.currentDistance = armLen;
                }
                // Keep rotation lag off until the view-target blend finishes so USpringArmComponent's
                // internal PreviousDesiredRot immediately resets to level (Roll = 0) without unrolling.
                ApplyCinematicBoom(marble, false);
                StabilizeMarbleCameraBoom(marble, g_CineCam.currentYaw, g_CineCam.currentPitch, true, true);
            }

            if (MemoryHelpers::IsValidLiveUObject(pc))
            {
                SDK::FRotator levelRot{};
                levelRot.Pitch = static_cast<double>(g_CineCam.currentPitch);
                levelRot.Yaw = static_cast<double>(g_CineCam.currentYaw);
                levelRot.Roll = 0.0;
                pc->SetControlRotation(levelRot);
            }

            g_CineCam.trackedVelocityMarble.Reset();
            g_CineCam.bHasPrevMarbleLoc = false;
        }

        bool SwitchToMarbleSmooth(
            SDK::APlayerController* pc,
            SDK::AMarble* targetMarble,
            float blendTime,
            const char* reason,
            bool bShowPlayerCard = true);

        bool ForceOutOfGroupDeathEscape(
            SDK::APlayerController* playerController,
            SDK::AMarbleRaceGameMode* gameMode,
            SDK::AMarbleRaceGameState* gameState,
            SDK::AFinishLine* finishLine,
            SDK::AMarble* excludeMarble)
        {
            if (!MemoryHelpers::IsValidLiveUObject(playerController))
                return false;

            SDK::AMarble* targetMarble = PickRandomAliveMarbleOutsideCurrentGroup(
                gameMode, gameState, finishLine, excludeMarble);
            if (!MemoryHelpers::IsValidLiveUObject(targetMarble))
                return false;

            const int prevMin = g_CineCam.groupMinRank;
            const int prevMax = g_CineCam.groupMaxRank;
            const int streakCount = g_CineCam.consecutiveFollowedDeaths;
            const std::string targetName = ExtractMarbleNameUtf8(targetMarble);

            Logger::Printf("[Camera] %d consecutive focused marble deaths detected; forcing out-of-group focus -> %s (outside group=[%d..%d]).\n",
                streakCount,
                targetName.empty() ? targetMarble->GetName().c_str() : targetName.c_str(),
                prevMin,
                prevMax);

            g_CineCam.consecutiveFollowedDeaths = 0;

            if (g_CineCam.bUsingNativeDirector)
            {
                if (g_CineCam.bDirectorSpringActive)
                {
                    GameThreadHook::SetFastCameraTickActive(false);
                    g_CineCam.bDirectorSpringActive = false;
                    g_CineCam.activeObstacleKind = ETrackObstacleKind::None;
                    g_CineCam.springTargetMarble.Reset();
                }
                StopNativeDirector(playerController);
                g_CineCam.bUsingNativeDirector = false;
            }
            g_CineCam.bDirectorRecoveryToChase = false;
            g_CineCam.lastTrackedDirectorMarble.Reset();
            g_CineCam.lastTrackedDirectorMarbleName.clear();

            return SwitchToMarbleSmooth(
                playerController,
                targetMarble,
                0.85f,
                "5 consecutive deaths - out-of-group escape",
                true);
        }

        bool SwitchToMarbleSmooth(
            SDK::APlayerController* pc,
            SDK::AMarble* targetMarble,
            float blendTime,
            const char* reason,
            bool bShowPlayerCard)
        {
            if (!MemoryHelpers::IsValidLiveUObject(pc) || !MemoryHelpers::IsValidLiveUObject(targetMarble))
                return false;

            float seedYaw = g_CineCam.currentYaw;
            float seedPitch = g_CineCam.currentPitch;
            CaptureLevelSeedYawPitch(pc, seedYaw, seedPitch);

            SDK::AMarble* prevMarble = g_CineCam.followedMarble.GetIfValid();
            if (!MemoryHelpers::IsValidLiveUObject(prevMarble))
            {
                SDK::AActor* curVt = pc->GetViewTarget();
                SDK::UClass* marbleClass = SDK::AMarble::StaticClass();
                if (MemoryHelpers::IsValidLiveUObject(curVt) && marbleClass && curVt->IsA(marbleClass))
                {
                    prevMarble = static_cast<SDK::AMarble*>(curVt);
                }
            }
            if (!MemoryHelpers::IsValidLiveUObject(prevMarble))
            {
                prevMarble = g_CineCam.lastObservedDirectorMarble.GetIfValid();
            }

            // Stabilize both outgoing and incoming marbles BEFORE SetViewTarget_Marble so neither
            // spring arm can inherit marble sphere roll during the view-target transition.
            if (MemoryHelpers::IsValidLiveUObject(prevMarble) && prevMarble != targetMarble)
            {
                StabilizeMarbleCameraBoom(prevMarble, seedYaw, seedPitch, false, true);
                g_CineCam.blendingFromMarble.Store(prevMarble);
            }
            else
            {
                g_CineCam.blendingFromMarble.Reset();
            }
            StabilizeMarbleCameraBoom(targetMarble, seedYaw, seedPitch, true, true);

            const float clampedBlend = std::clamp(blendTime, 0.0f, 3.0f);
            const bool bSamePlayerAlreadyFocused =
                !g_CineCam.bSuppressPlayerCard &&
                (g_CineCam.followedMarble.GetIfValid() == targetMarble) &&
                (pc->GetViewTarget() == static_cast<SDK::AActor*>(targetMarble));

            if (!bSamePlayerAlreadyFocused || !bShowPlayerCard)
            {
                // bLockOutgoing = true freezes the outgoing POV at the exact pre-switch camera
                // transform so APlayerCameraManager never polls prevMarble's rolling actor rotation
                // after prevMarble->EndViewTarget() tears down its boom during the blend.
                SDK::UMOSGameplayStatics::SetViewTarget_Marble(
                    pc,
                    targetMarble,
                    clampedBlend,
                    SDK::EViewTargetBlendFunction::VTBlend_Cubic,
                    2.0f,
                    true);

                if (pc->GetViewTarget() != targetMarble)
                {
                    if (SDK::AMarbleRacePlayerController* racePC = AsMarbleRacePlayerController(pc))
                    {
                        racePC->SetViewTarget_Marble(targetMarble);
                    }
                }
            }

            // Re-stabilize immediately AFTER SetViewTarget_Marble because BecomeViewTarget/EndViewTarget
            // can create or reset _CameraBoom / CameraComponent rotation inheritance flags.
            StabilizeMarbleCameraBoom(targetMarble, seedYaw, seedPitch, true, true);
            if (MemoryHelpers::IsValidLiveUObject(prevMarble) && prevMarble != targetMarble)
            {
                StabilizeMarbleCameraBoom(prevMarble, seedYaw, seedPitch, false, true);
            }

            if (bShowPlayerCard)
            {
                g_CineCam.bSuppressPlayerCard = false;
            }
            else
            {
                g_CineCam.bSuppressPlayerCard = true;
                HideRacePlayerCard();
            }

            const auto now = std::chrono::steady_clock::now();
            const std::string prevName = !g_CineCam.followedMarbleName.empty()
                ? g_CineCam.followedMarbleName
                : g_CineCam.lastLoggedViewedPlayer;
            const std::string newName = ExtractMarbleNameUtf8(targetMarble);
            const bool bChangedPlayer = (prevMarble != targetMarble) &&
                (prevName.empty() || !EqualsIgnoreCase(prevName, newName));
            SwitchCooldownInfo switchInfo{};
            bool bHasSwitchInfo = false;
            const int64_t blendMs = static_cast<int64_t>(clampedBlend * 1000.0f);
            if (bChangedPlayer || g_CineCam.lastPlayerSwitchTime == std::chrono::steady_clock::time_point{})
            {
                RecordPlayerSwitchAndApplyCooldown(prevMarble, prevName, targetMarble, newName, now, blendMs, &switchInfo);
                bHasSwitchInfo = true;
            }
            else
            {
                MarkCameraTransitionStarted(now, blendMs);
                SyncPlacementGroupToMarble(targetMarble, newName);
            }

            g_CineCam.followedMarble.Store(targetMarble);
            g_CineCam.followedMarbleName = newName;
            g_CineCam.followedMarbleLastTrackLeftM = GetMarbleTrackDistanceLeftSafe(targetMarble);
            g_CineCam.bOcclusionOverrideActive = false;
            g_CineCam.occlusionDistanceScale = 1.0f;
            g_CineCam.lastOcclusionCheckTime = {};
            g_CineCam.occlusionHoldUntil = {};
            g_CineCam.chaseBlockedSince = {};
            g_CineCam.chaseClearSince = {};
            g_CineCam.cameraCollisionSince = {};
            g_CineCam.cameraCollisionClearSince = {};
            g_CineCam.collisionRecoveryStreak = 0;
            g_CineCam.currentBoomLagSpeed = 6.5f;
            g_CineCam.currentBoomRotLagSpeed = 5.0f;
            g_CineCam.blendFinishTime = now + std::chrono::milliseconds(static_cast<int>(clampedBlend * 1000.0f) + 120);
            g_CineCam.reacquireFailures = 0;

            if (g_CineCam.bActive)
            {
                SeedChaseFromMarbleOrController(pc, targetMarble);
            }

            const std::string displayName = g_CineCam.followedMarbleName.empty()
                ? targetMarble->GetName()
                : g_CineCam.followedMarbleName;
            LogCameraPlayerSwitch(
                displayName,
                targetMarble,
                reason ? reason : "switch",
                true,
                bHasSwitchInfo ? &switchInfo : nullptr);
            return true;
        }

        std::string BuildMarbleFocusSummary(
            const std::string& prefix,
            const std::string& displayName,
            SDK::AMarble* targetMarble,
            SDK::AMarbleRaceGameMode* gameMode,
            SDK::AMarbleRaceGameState* gameState,
            SDK::AFinishLine* finishLine)
        {
            SDK::FVector finishPos{};
            const bool bHasFinishPos = MemoryHelpers::IsValidLiveUObject(finishLine);
            if (bHasFinishPos)
            {
                finishPos = finishLine->K2_GetActorLocation();
            }

            std::string resolvedName = displayName;
            if (resolvedName.empty() && MemoryHelpers::IsValidLiveUObject(targetMarble))
            {
                resolvedName = ExtractMarbleNameUtf8(targetMarble);
            }
            if (resolvedName.empty())
            {
                resolvedName = GetSpectatedPlayerName();
            }
            if (resolvedName.empty())
            {
                return prefix + "a player.";
            }

            LiveRacerInfo info{};
            SDK::FVector pos{};
            if (MemoryHelpers::IsValidLiveUObject(targetMarble))
            {
                PopulateRacerActorData(targetMarble, finishPos, bHasFinishPos, info, pos);
            }

            std::string summary = prefix + resolvedName;
            std::vector<std::string> details;
            if (info.bIsLapsMarble && info.Lap > 0)
            {
                if (MemoryHelpers::IsValidLiveUObject(gameMode) &&
                    gameMode->IsA(SDK::AMarbleLapsRaceGameMode::StaticClass()))
                {
                    const int reqLaps = static_cast<SDK::AMarbleLapsRaceGameMode*>(gameMode)->RequiredLaps;
                    if (reqLaps > 0)
                        details.push_back("Lap " + std::to_string(info.Lap) + "/" + std::to_string(reqLaps));
                    else
                        details.push_back("Lap " + std::to_string(info.Lap));
                }
                else
                {
                    details.push_back("Lap " + std::to_string(info.Lap));
                }
            }
            if (info.SpeedMetersPerSec >= 0.0f)
            {
                char buf[32];
                snprintf(buf, sizeof(buf), "%.1f m/s", info.SpeedMetersPerSec);
                details.push_back(buf);
            }
            if (!info.bIsLapsMarble && info.DistanceToFinishMeters >= 0.0f)
            {
                char buf[32];
                snprintf(buf, sizeof(buf), "%.0fm to finish", info.DistanceToFinishMeters);
                details.push_back(buf);
            }
            if (MemoryHelpers::IsValidLiveUObject(targetMarble) &&
                IsMarbleFinished(targetMarble, gameMode, gameState, finishLine))
            {
                details.push_back("finished");
            }

            if (!details.empty())
            {
                summary += " (";
                for (size_t i = 0; i < details.size(); ++i)
                {
                    if (i > 0) summary += ", ";
                    summary += details[i];
                }
                summary += ")";
            }
            summary += ".";
            return summary;
        }

        SDK::AMarble* FindActiveMarbleByNameCaseInsensitive(
            SDK::AMarbleRaceGameMode* gameMode,
            SDK::AMarbleRaceGameState* gameState,
            SDK::AFinishLine* finishLine,
            const std::string& rawQuery,
            bool* outFoundDeadOrInactive)
        {
            if (outFoundDeadOrInactive)
                *outFoundDeadOrInactive = false;

            std::string query = TrimAsciiWhitespace(rawQuery);
            if (!query.empty() && query[0] == '@')
            {
                query = TrimAsciiWhitespace(query.substr(1));
            }
            if (query.empty())
                return nullptr;

            // 1. Try the native GameMode lookup first.
            if (SDK::AMarble* direct = FindMarbleByNameSafe(gameMode, query))
            {
                if (!IsMarbleDeadOrInvalid(direct))
                    return direct;
                if (outFoundDeadOrInactive)
                    *outFoundDeadOrInactive = true;
            }

            // 2. Fall back to case-insensitive scan across all live non-ghost marbles (checks username, displayname, PlayerState name).
            SDK::UClass* marbleClass = SDK::AMarble::StaticClass();
            if (!marbleClass || !SDK::UObject::GObjects)
                return nullptr;

            SDK::AMarble* finishedFallback = nullptr;
            const int objCount = SDK::UObject::GObjects->Num();
            for (int i = objCount - 1; i >= 0; --i)
            {
                if (i >= SDK::UObject::GObjects->Num())
                    break;

                SDK::UObject* obj = SDK::UObject::GObjects->GetByIndex(i);
                if (!MemoryHelpers::IsValidLiveUObject(obj) || !obj->IsA(marbleClass))
                    continue;

                auto* marble = static_cast<SDK::AMarble*>(obj);
                if (IsGhostMarble(marble))
                    continue;

                std::vector<std::string> variants;
                CollectMarbleNameVariants(marble, variants);
                bool bMatched = false;
                for (const auto& variant : variants)
                {
                    if (EqualsIgnoreCase(variant, query))
                    {
                        bMatched = true;
                        break;
                    }
                }
                if (!bMatched)
                    continue;

                if (IsMarbleDeadOrInvalid(marble))
                {
                    if (outFoundDeadOrInactive)
                        *outFoundDeadOrInactive = true;
                    continue;
                }

                if (!IsMarbleFinished(marble, gameMode, gameState, finishLine))
                {
                    return marble;
                }
                if (!finishedFallback)
                {
                    finishedFallback = marble;
                }
            }

            return finishedFallback;
        }
    }

    void ResetCinematicCameraState()
    {
        GameThreadHook::SetFastCameraTickActive(false);
        StopNativeDirector(GetLocalPlayerController());
        RestoreBoomOnLastMarble(true);
        if (g_CineCam.bAppliedCinePreset)
        {
            ApplyCineLookPresetSafe(SDK::ECineCameraLookPreset::Off, false);
        }
        const bool bKeepFastCallback = g_CineCam.bFastCameraCallbackRegistered;
        g_CineCam = CinematicCameraState{};
        g_CineCam.bFastCameraCallbackRegistered = bKeepFastCallback;
        ResetSmartCameraSelector();
    }

    int64_t GetCameraPlayerSwitchDelayRemainingMs()
    {
        return GetRemainingPlayerSwitchDelayMs(std::chrono::steady_clock::now());
    }

    bool GetCameraPlacementGroupBounds(int& outCenterRank, int& outMinRank, int& outMaxRank)
    {
        if (g_CineCam.currentPlacementRank < kMinPlacementRank)
        {
            SDK::AMarble* followed = g_CineCam.followedMarble.GetIfValid();
            if (followed || !g_CineCam.followedMarbleName.empty())
            {
                SyncPlacementGroupToMarble(followed, g_CineCam.followedMarbleName);
            }
        }

        if (g_CineCam.currentPlacementRank < kMinPlacementRank)
        {
            outCenterRank = 0;
            outMinRank = 0;
            outMaxRank = 0;
            return false;
        }

        outCenterRank = g_CineCam.currentPlacementRank;
        outMinRank = g_CineCam.groupMinRank;
        outMaxRank = g_CineCam.groupMaxRank;
        return true;
    }

    bool FocusMarbleAtPositionSmooth(int position, float blendTime, std::string* outSummary)
    {
        if (outSummary)
            outSummary->clear();

        if (position < 1)
            position = 1;

        SDK::APlayerController* playerController = GetLocalPlayerController();
        SDK::AMarbleRaceGameMode* gameMode = GetMarbleGameMode();
        if (!MemoryHelpers::IsValidLiveUObject(playerController) || !MemoryHelpers::IsValidLiveUObject(gameMode))
        {
            return false;
        }

        SDK::AMarble* targetMarble = FindMarbleAtInternalPlacement(position);
        if (!MemoryHelpers::IsValidLiveUObject(targetMarble))
        {
            return false;
        }

        const auto now = std::chrono::steady_clock::now();
        const bool bAlreadyFollowingTarget =
            !g_CineCam.bUsingNativeDirector &&
            (playerController->GetViewTarget() == static_cast<SDK::AActor*>(targetMarble));
        if (!bAlreadyFollowingTarget)
        {
            const int64_t remainingMs = GetRemainingPlayerSwitchDelayMs(now);
            if (remainingMs > 0)
            {
                if (outSummary)
                    *outSummary = FormatPlayerSwitchWaitMessage(remainingMs);
                return false;
            }
        }

        // Explicit marble focus hands control to our chase camera until race end (switching to a random alive player on finish/death).
        if (g_CineCam.bUsingNativeDirector)
        {
            StopNativeDirector(playerController);
            g_CineCam.bUsingNativeDirector = false;
        }
        g_CineCam.bDirectorRecoveryToChase = false;
        ResetConsecutiveDeathStreak();
        return SwitchToMarbleSmooth(playerController, targetMarble, blendTime, "position focus");
    }

    bool FocusRandomMarbleSmooth(float blendTime, std::string* outSummary)
    {
        if (outSummary)
            outSummary->clear();

        const auto now = std::chrono::steady_clock::now();
        const int64_t remainingMs = GetRemainingPlayerSwitchDelayMs(now);
        if (remainingMs > 0)
        {
            if (outSummary)
                *outSummary = FormatPlayerSwitchWaitMessage(remainingMs);
            return false;
        }

        SDK::APlayerController* playerController = GetLocalPlayerController();
        SDK::AMarbleRaceGameMode* gameMode = GetMarbleGameMode();
        if (!MemoryHelpers::IsValidLiveUObject(playerController) || !MemoryHelpers::IsValidLiveUObject(gameMode))
        {
            if (outSummary)
                *outSummary = "Could not find an active race to focus a random player.";
            return false;
        }

        SDK::AMarbleRaceGameState* gameState = GetActiveRaceGameState(gameMode);
        SDK::AFinishLine* finishLine = GetFinishLineActor(gameMode, gameState);

        SDK::AMarble* currentMarble = nullptr;
        SDK::AActor* viewTarget = playerController->GetViewTarget();
        SDK::UClass* marbleClass = SDK::AMarble::StaticClass();
        if (MemoryHelpers::IsValidLiveUObject(viewTarget) && marbleClass && viewTarget->IsA(marbleClass))
        {
            currentMarble = static_cast<SDK::AMarble*>(viewTarget);
        }

        // Prefer switching to a different random alive unfinished player when multiple racers are active.
        SDK::AMarble* targetMarble = PickRandomAliveMarble(gameMode, gameState, finishLine, currentMarble);
        if (!targetMarble && currentMarble)
        {
            targetMarble = PickRandomAliveMarble(gameMode, gameState, finishLine, nullptr);
        }
        if (!targetMarble)
        {
            SDK::AMarble* pos1 = FindMarbleAtInternalPlacement(1);
            if (MemoryHelpers::IsValidLiveUObject(pos1) &&
                !IsMarbleDeadOrInvalid(pos1) &&
                !IsMarbleFallingOffMap(pos1))
            {
                targetMarble = pos1;
            }
        }

        if (!MemoryHelpers::IsValidLiveUObject(targetMarble))
        {
            if (outSummary)
                *outSummary = "Could not find any active players to focus right now.";
            return false;
        }

        if (g_CineCam.bUsingNativeDirector)
        {
            StopNativeDirector(playerController);
            g_CineCam.bUsingNativeDirector = false;
        }
        g_CineCam.bDirectorRecoveryToChase = false;
        ResetConsecutiveDeathStreak();

        if (!SwitchToMarbleSmooth(playerController, targetMarble, blendTime, "random player focus", true))
        {
            if (outSummary)
                *outSummary = "Failed to switch the camera to a random player.";
            return false;
        }

        if (outSummary)
        {
            const std::string targetName = ExtractMarbleNameUtf8(targetMarble);
            *outSummary = BuildMarbleFocusSummary(
                "Now focusing random player: ",
                targetName,
                targetMarble,
                gameMode,
                gameState,
                finishLine);
        }
        return true;
    }

    bool FocusRandomMarbleInCurrentGroupSmooth(float blendTime, std::string* outSummary)
    {
        if (outSummary)
            outSummary->clear();

        const auto now = std::chrono::steady_clock::now();
        const int64_t remainingMs = GetRemainingPlayerSwitchDelayMs(now);
        if (remainingMs > 0)
        {
            if (outSummary)
                *outSummary = FormatPlayerSwitchWaitMessage(remainingMs);
            return false;
        }

        SDK::APlayerController* playerController = GetLocalPlayerController();
        SDK::AMarbleRaceGameMode* gameMode = GetMarbleGameMode();
        if (!MemoryHelpers::IsValidLiveUObject(playerController) || !MemoryHelpers::IsValidLiveUObject(gameMode))
        {
            if (outSummary)
                *outSummary = "Could not find an active race to focus a player in the current group.";
            return false;
        }

        SDK::AMarbleRaceGameState* gameState = GetActiveRaceGameState(gameMode);
        SDK::AFinishLine* finishLine = GetFinishLineActor(gameMode, gameState);

        SDK::AMarble* currentMarble = nullptr;
        SDK::AActor* viewTarget = playerController->GetViewTarget();
        SDK::UClass* marbleClass = SDK::AMarble::StaticClass();
        if (MemoryHelpers::IsValidLiveUObject(viewTarget) && marbleClass && viewTarget->IsA(marbleClass))
        {
            currentMarble = static_cast<SDK::AMarble*>(viewTarget);
            SyncPlacementGroupToMarble(currentMarble);
        }

        SDK::AMarble* targetMarble = PickRandomAliveMarbleInCurrentGroup(gameMode, gameState, finishLine, currentMarble, true);
        if (!MemoryHelpers::IsValidLiveUObject(targetMarble))
        {
            if (outSummary)
                *outSummary = "Could not find any active players to focus right now.";
            return false;
        }

        if (g_CineCam.bUsingNativeDirector)
        {
            StopNativeDirector(playerController);
            g_CineCam.bUsingNativeDirector = false;
        }
        g_CineCam.bDirectorRecoveryToChase = false;
        ResetConsecutiveDeathStreak();

        if (!SwitchToMarbleSmooth(playerController, targetMarble, blendTime, "group player focus", true))
        {
            if (outSummary)
                *outSummary = "Failed to switch the camera to a player in the current placement group.";
            return false;
        }

        if (outSummary)
        {
            const std::string targetName = ExtractMarbleNameUtf8(targetMarble);
            *outSummary = BuildMarbleFocusSummary(
                "Now focusing group player: ",
                targetName,
                targetMarble,
                gameMode,
                gameState,
                finishLine);
        }
        return true;
    }

    bool FocusMarbleByNameSmooth(const std::string& playerName, float blendTime, std::string* outSummary)
    {
        if (outSummary)
            outSummary->clear();

        std::string trimmedQuery = TrimAsciiWhitespace(playerName);
        if (!trimmedQuery.empty() && trimmedQuery[0] == '@')
        {
            trimmedQuery = TrimAsciiWhitespace(trimmedQuery.substr(1));
        }
        if (trimmedQuery.empty())
        {
            if (outSummary)
                *outSummary = "Please provide a non-empty player username.";
            return false;
        }

        SDK::APlayerController* playerController = GetLocalPlayerController();
        SDK::AMarbleRaceGameMode* gameMode = GetMarbleGameMode();
        if (!MemoryHelpers::IsValidLiveUObject(playerController) || !MemoryHelpers::IsValidLiveUObject(gameMode))
        {
            if (outSummary)
                *outSummary = "Could not find an active race to focus that player.";
            return false;
        }

        SDK::AMarbleRaceGameState* gameState = GetActiveRaceGameState(gameMode);
        SDK::AFinishLine* finishLine = GetFinishLineActor(gameMode, gameState);

        bool bFoundInactive = false;
        SDK::AMarble* targetMarble = FindActiveMarbleByNameCaseInsensitive(
            gameMode,
            gameState,
            finishLine,
            trimmedQuery,
            &bFoundInactive);

        if (!MemoryHelpers::IsValidLiveUObject(targetMarble))
        {
            if (outSummary)
            {
                if (bFoundInactive)
                {
                    *outSummary = "Player '" + trimmedQuery + "' has been eliminated or is no longer active in the race.";
                }
                else
                {
                    *outSummary = "Could not find an active player named '" + trimmedQuery + "' in the race.";
                }
            }
            return false;
        }

        const auto now = std::chrono::steady_clock::now();
        const bool bAlreadyFollowingTarget =
            !g_CineCam.bUsingNativeDirector &&
            (playerController->GetViewTarget() == static_cast<SDK::AActor*>(targetMarble));
        if (!bAlreadyFollowingTarget)
        {
            const int64_t remainingMs = GetRemainingPlayerSwitchDelayMs(now);
            if (remainingMs > 0)
            {
                if (outSummary)
                    *outSummary = FormatPlayerSwitchWaitMessage(remainingMs);
                return false;
            }
        }

        if (g_CineCam.bUsingNativeDirector)
        {
            StopNativeDirector(playerController);
            g_CineCam.bUsingNativeDirector = false;
        }
        g_CineCam.bDirectorRecoveryToChase = false;
        ResetConsecutiveDeathStreak();

        if (!SwitchToMarbleSmooth(playerController, targetMarble, blendTime, "player focus", true))
        {
            if (outSummary)
                *outSummary = "Failed to switch the camera to '" + trimmedQuery + "'.";
            return false;
        }

        if (outSummary)
        {
            std::string targetName = ExtractMarbleNameUtf8(targetMarble);
            if (targetName.empty())
                targetName = trimmedQuery;

            *outSummary = BuildMarbleFocusSummary(
                "Now focusing ",
                targetName,
                targetMarble,
                gameMode,
                gameState,
                finishLine);
        }
        return true;
    }

    bool SetCinematicCameraEnabled(bool bEnable, std::string* outTargetName)
    {
        if (outTargetName)
            outTargetName->clear();

        SDK::APlayerController* playerController = GetLocalPlayerController();

        if (!bEnable)
        {
            if (MemoryHelpers::IsValidLiveUObject(playerController))
            {
                StopNativeDirector(playerController);
            }
            else
            {
                RestoreDirectorSettings();
            }
            RestoreBoomOnLastMarble(true);
            if (g_CineCam.bAppliedCinePreset)
            {
                ApplyCineLookPresetSafe(SDK::ECineCameraLookPreset::Off, false);
            }
            g_CineCam.bActive = false;
            g_CineCam.bUsingNativeDirector = false;
            g_CineCam.bDirectorRecoveryToChase = false;
            g_CineCam.bSuppressPlayerCard = false;
            g_CineCam.bAppliedCinePreset = false;
            g_CineCam.bOcclusionOverrideActive = false;
            g_CineCam.lastLoggedShot = -1;
            g_CineCam.followedMarble.Reset();
            g_CineCam.followedMarbleName.clear();
            g_CineCam.blendingFromMarble.Reset();
            g_CineCam.lastLoggedViewedPlayer.clear();
            g_CineCam.pendingViewedPlayer.clear();
            g_CineCam.pendingViewedPlayerStreak = 0;
            g_CineCam.lastPlayerSwitchTime = {};
            g_CineCam.playerSwitchCooldownUntil = {};
            g_CineCam.cameraTransitionFinishTime = {};
            g_CineCam.lastPassiveDirectorSwitchLogTime = {};
            g_CineCam.lastPlayerSwitchCooldownMs = 0;
            g_CineCam.currentPlacementRank = 0;
            g_CineCam.groupMinRank = 0;
            g_CineCam.groupMaxRank = 0;
            g_CineCam.consecutiveFollowedDeaths = 0;
            g_CineCam.lastCountedDeadMarbleName.clear();
            g_CineCam.lastCountedDeadMarblePtr = nullptr;
            g_CineCam.lastTrackedDirectorMarble.Reset();
            g_CineCam.lastTrackedDirectorMarbleName.clear();
            g_CineCam.lastTrackedDirectorMarbleLastTrackLeftM = -1.0f;
            g_CineCam.lastObservedDirectorMarble.Reset();
            g_CineCam.followedMarbleLastTrackLeftM = -1.0f;
            g_CineCam.lastObservedFinishedCount = 0;
            g_CineCam.directorShotChangeWindowStart = {};
            g_CineCam.directorShotChangesInWindow = 0;
            g_CineCam.lastFinishChurnEscapeTime = {};
            g_CineCam.lastSmartPickSummary.clear();
            g_CineCam.lastSmartEvalTime = {};
            g_CineCam.lastSmartHistoryTime = {};
            g_CineCam.currentMarbleDwellStart = {};
            ResetSmartCameraSelector();
            g_CineCam.cameraCollisionSince = {};
            g_CineCam.cameraCollisionClearSince = {};
            g_CineCam.lastCollisionRecoveryTime = {};
            g_CineCam.collisionRecoveryStreak = 0;
            g_CineCam.prevDirectorTelemetryCollisionFrames = 0;
            g_CineCam.bHasPrevDirectorTelemetry = false;
            g_CineCam.lastCollisionHitName.clear();
            g_CineCam.collisionClearedWorld = nullptr;
            g_CineCam.collisionClearedPrimitives.clear();
            g_CineCam.lastWorldCollisionSweepTime = {};
            Logger::Printf("[Camera] Disabled.\n");
            return true;
        }

        if (!MemoryHelpers::IsValidLiveUObject(playerController))
        {
            Logger::Printf("[Camera] Failed to enable: PlayerController not found.\n");
            return false;
        }

        const auto now = std::chrono::steady_clock::now();
        DisableWorldCameraCollision(SDK::UWorld::GetWorld(), playerController, nullptr, true);
        SDK::AActor* initialViewTarget = playerController->GetViewTarget();

        // 1. Prefer the native Broadcast Procedural Race Auto-Camera Director (Pack/Chase/Establishing/Leader shots),
        //    tuned for further distance, collision-free motion, and supervised by our occlusion/finish watchdog.
        std::string directorShotName;
        if (TryStartNativeDirector(playerController, 1.0f, &directorShotName))
        {
            g_CineCam.bActive = true;
            g_CineCam.bAppliedCinePreset = false;
            g_CineCam.currentDistance = 1550.0f;
            g_CineCam.lastTickTime = now;
            g_CineCam.lastReacquireAttempt = now;
            g_CineCam.lastDebugLogTime = now;
            g_CineCam.elapsedSec = 0.0f;
            g_CineCam.reacquireFailures = 0;

            SDK::AActor* newVt = playerController->GetViewTarget();
            Logger::Printf("[Camera] Broadcast director ACTIVE (viewTarget=%s, shot=%s, distScale=%.2fx, watchdog=ON)\n",
                MemoryHelpers::IsValidLiveUObject(newVt) ? newVt->GetName().c_str() : "<null>",
                directorShotName.c_str(),
                kBaseDirectorDistanceScale);

            if (outTargetName)
                *outTargetName = "Auto-Camera Director (" + directorShotName + ")";
            return true;
        }

        // 2. Fallback: Direct world-space collision-free spring-arm chase camera with further distance,
        //    blocked-view angle recovery, and random alive player switching on finish/death.
        SDK::AMarbleRaceGameMode* gameMode = GetMarbleGameMode();
        SDK::AMarbleRaceGameState* gameState = GetActiveRaceGameState(gameMode);
        SDK::AFinishLine* finishLine = GetFinishLineActor(gameMode, gameState);

        SDK::UClass* marbleClass = SDK::AMarble::StaticClass();
        SDK::AMarble* activeMarble = nullptr;
        bool bNeedsViewTargetSwitch = false;

        if (MemoryHelpers::IsValidLiveUObject(initialViewTarget) && marbleClass && initialViewTarget->IsA(marbleClass))
        {
            auto* candidate = static_cast<SDK::AMarble*>(initialViewTarget);
            if (!IsMarbleDeadOrInvalid(candidate) &&
                !IsMarbleFinished(candidate, gameMode, gameState, finishLine) &&
                !IsMarbleFallingOffMap(candidate))
            {
                activeMarble = candidate;
            }
        }

        if (!activeMarble && MemoryHelpers::IsValidLiveUObject(gameMode))
        {
            SDK::AMarble* leader = FindMarbleAtInternalPlacement(1);
            if (MemoryHelpers::IsValidLiveUObject(leader) &&
                !IsMarbleDeadOrInvalid(leader) &&
                !IsMarbleFinished(leader, gameMode, gameState, finishLine) &&
                !IsMarbleFallingOffMap(leader))
            {
                activeMarble = leader;
                bNeedsViewTargetSwitch = true;
            }
        }

        if (!activeMarble)
        {
            activeMarble = PickRandomAliveMarble(gameMode, gameState, finishLine, nullptr);
            if (activeMarble)
            {
                bNeedsViewTargetSwitch = true;
            }
        }

        if (!activeMarble && MemoryHelpers::IsValidLiveUObject(gameMode))
        {
            SDK::AMarble* fallbackLeader = FindMarbleAtInternalPlacement(1);
            if (MemoryHelpers::IsValidLiveUObject(fallbackLeader))
            {
                activeMarble = fallbackLeader;
                bNeedsViewTargetSwitch = true;
            }
        }

        g_CineCam.bActive = true;
        g_CineCam.bUsingNativeDirector = false;
        g_CineCam.bDirectorRecoveryToChase = false;
        g_CineCam.bSuppressPlayerCard = false;
        g_CineCam.bAppliedCinePreset = true;
        g_CineCam.bOcclusionOverrideActive = false;
        g_CineCam.occlusionDistanceScale = 1.0f;
        g_CineCam.currentDistance = 1550.0f;
        g_CineCam.lastTickTime = now;
        g_CineCam.lastReacquireAttempt = now;
        g_CineCam.lastDebugLogTime = now;
        g_CineCam.lastOcclusionCheckTime = {};
        g_CineCam.occlusionHoldUntil = {};
        g_CineCam.blendFinishTime = now;
        g_CineCam.elapsedSec = 0.0f;
        g_CineCam.reacquireFailures = 0;

        if (activeMarble)
        {
            if (bNeedsViewTargetSwitch)
            {
                SwitchToMarbleSmooth(playerController, activeMarble, 0.75f, "race start");
            }
            else
            {
                g_CineCam.followedMarble.Store(activeMarble);
                g_CineCam.followedMarbleName = ExtractMarbleNameUtf8(activeMarble);
                SeedChaseFromMarbleOrController(playerController, activeMarble);
                const std::string displayName = g_CineCam.followedMarbleName.empty()
                    ? activeMarble->GetName()
                    : g_CineCam.followedMarbleName;
                LogCameraPlayerSwitch(displayName, activeMarble, "race start", true, nullptr);
            }
        }
        else
        {
            g_CineCam.followedMarble.Reset();
            g_CineCam.followedMarbleName.clear();
            SeedChaseFromMarbleOrController(playerController, nullptr);
        }

        ApplyCineLookPresetSafe(SDK::ECineCameraLookPreset::CleanCloseUp, true);

        SDK::AActor* finalVt = playerController->GetViewTarget();
        Logger::Printf("[Camera] Chase fallback ACTIVE (viewTarget=%s, marble=%s, seedYaw=%.1f, seedPitch=%.1f, dist=%.0f, occlusionRecovery=ON)\n",
            MemoryHelpers::IsValidLiveUObject(finalVt) ? finalVt->GetName().c_str() : "<null>",
            activeMarble ? ExtractMarbleNameUtf8(activeMarble).c_str() : "<none>",
            g_CineCam.currentYaw,
            g_CineCam.currentPitch,
            g_CineCam.currentDistance);

        if (outTargetName && activeMarble)
        {
            *outTargetName = ExtractMarbleNameUtf8(activeMarble);
        }
        return true;
    }

    void UpdateCinematicCamera(bool bUseCustomDistance, float customDistance)
    {
        if (!g_CineCam.bActive)
            return;

        SDK::APlayerController* playerController = GetLocalPlayerController();
        if (!MemoryHelpers::IsValidLiveUObject(playerController))
            return;

        const auto now = std::chrono::steady_clock::now();
        float dt = 0.016f;
        if (g_CineCam.lastTickTime != std::chrono::steady_clock::time_point{})
        {
            dt = std::chrono::duration<float>(now - g_CineCam.lastTickTime).count();
        }
        g_CineCam.lastTickTime = now;
        dt = std::clamp(dt, 0.001f, 0.10f);
        g_CineCam.elapsedSec += dt;

        const float customDistMult = bUseCustomDistance
            ? std::clamp(customDistance / 1500.0f, 0.45f, 2.5f)
            : 1.0f;

        SDK::AMarbleRaceGameMode* gameMode = GetMarbleGameMode();
        SDK::AMarbleRaceGameState* gameState = GetActiveRaceGameState(gameMode);
        SDK::AFinishLine* finishLine = GetFinishLineActor(gameMode, gameState);
        const int curFinishedCount = MemoryHelpers::IsValidLiveUObject(finishLine)
            ? finishLine->PlayersFinished.Num()
            : 0;

        // Update smart weighted selector's per-marble history (rank climb, stall/void detection, screen time) every 150ms.
        if (IsSmartCameraSwitchingEnabled() &&
            (g_CineCam.lastSmartHistoryTime == std::chrono::steady_clock::time_point{} ||
             (now - g_CineCam.lastSmartHistoryTime) >= std::chrono::milliseconds(150)))
        {
            const float histDt = (g_CineCam.lastSmartHistoryTime != std::chrono::steady_clock::time_point{})
                ? std::chrono::duration<float>(now - g_CineCam.lastSmartHistoryTime).count()
                : 0.15f;
            g_CineCam.lastSmartHistoryTime = now;
            InternalPlacementSnapshot histSnap{};
            if (UpdateInternalPlacementList(&histSnap, false) && histSnap.bValid)
            {
                SDK::AMarble* curViewed = g_CineCam.bUsingNativeDirector
                    ? (g_CineCam.bDirectorSpringActive
                        ? g_CineCam.springTargetMarble.GetIfValid()
                        : g_CineCam.lastObservedDirectorMarble.GetIfValid())
                    : g_CineCam.followedMarble.GetIfValid();
                const std::string curViewedName = g_CineCam.bUsingNativeDirector
                    ? g_CineCam.lastLoggedViewedPlayer
                    : g_CineCam.followedMarbleName;
                UpdateSmartCameraHistory(histSnap, curViewed, curViewedName, histDt, now);
            }
        }

        // Periodically sweep any newly spawned world primitives / spring arms / cameras so camera collision stays 100% off.
        if (g_CineCam.lastWorldCollisionSweepTime == std::chrono::steady_clock::time_point{} ||
            (now - g_CineCam.lastWorldCollisionSweepTime) >= std::chrono::milliseconds(1000))
        {
            SDK::AMOSPlayerController* sweepPC = AsMOSPlayerController(playerController);
            SDK::ARaceAutoCameraDirector* sweepDirector =
                (sweepPC && MemoryHelpers::IsValidLiveUObject(sweepPC->ProceduralRaceCameraDirector))
                ? sweepPC->ProceduralRaceCameraDirector
                : nullptr;
            DisableWorldCameraCollision(SDK::UWorld::GetWorld(), playerController, sweepDirector, false);
        }

        // 0. Native Broadcast Auto-Camera Director mode (Pack/Chase/Establishing/Leader) with occlusion & finish watchdog.
        if (g_CineCam.bUsingNativeDirector)
        {
            SDK::AMOSPlayerController* mosPC = AsMOSPlayerController(playerController);
            if (IsNativeDirectorActive(mosPC))
            {
                SDK::ARaceAutoCameraDirector* director =
                    (mosPC && MemoryHelpers::IsValidLiveUObject(mosPC->ProceduralRaceCameraDirector))
                    ? mosPC->ProceduralRaceCameraDirector
                    : nullptr;

                if (director)
                {
                    ConfigureDirectorSettings(director, customDistMult, g_CineCam.activeDirectorStyle);

                    // 1. Periodic watchdog, obstacle scanner (opaque Funnel/Hopper, Plinko, Tunnel), and cinematic style controller.
                    if (g_CineCam.directorWatchdogLastCheck == std::chrono::steady_clock::time_point{} ||
                        (now - g_CineCam.directorWatchdogLastCheck) >= std::chrono::milliseconds(150))
                    {
                        g_CineCam.directorWatchdogLastCheck = now;

                        std::vector<SDK::AMarble*> aliveMarbles = CollectAliveUnfinishedMarbles(gameMode, gameState, finishLine, nullptr);

                        SDK::AMarble* primaryMarble = GetTrackLeaderMarble(aliveMarbles);
                        SDK::AMarble* viewedDirectorMarble = g_CineCam.lastObservedDirectorMarble.GetIfValid();
                        if (!MemoryHelpers::IsValidLiveUObject(viewedDirectorMarble) ||
                            IsMarbleDeadOrInvalid(viewedDirectorMarble) ||
                            IsMarbleFinished(viewedDirectorMarble, gameMode, gameState, finishLine))
                        {
                            viewedDirectorMarble = nullptr;
                        }

                        const DirectorSceneMetrics metrics = !aliveMarbles.empty()
                            ? ComputeDirectorSceneMetrics(aliveMarbles, gameMode, finishLine, now)
                            : DirectorSceneMetrics{};

                        // A0. Track & log which player the Broadcast Director camera is currently viewing (when switching players),
                        //     and detect consecutive deaths of the currently focused marble so we force an out-of-group escape at 5 in a row.
                        if (!aliveMarbles.empty() && !g_CineCam.bDirectorSpringActive)
                        {
                            const auto activeShot = director->GetActiveShot();
                            const bool bShotChanged = (static_cast<int>(activeShot) != g_CineCam.lastLoggedShot);
                            UpdateBroadcastViewedPlayerLog(
                                director,
                                playerController,
                                aliveMarbles,
                                AutoCameraShotTypeToString(activeShot),
                                bShotChanged);

                            // Check for Tier-2 fresh Neuro modifier spotlight (mass/size sabotage) so chat sees the effect!
                            if (IsSmartCameraSwitchingEnabled() &&
                                (g_CineCam.lastSmartEvalTime == std::chrono::steady_clock::time_point{} ||
                                 (now - g_CineCam.lastSmartEvalTime) >= std::chrono::milliseconds(400)))
                            {
                                g_CineCam.lastSmartEvalTime = now;
                                const InternalPlacementSnapshot& dirSnap = GetInternalPlacementList();
                                if (dirSnap.bValid)
                                {
                                    const SmartSelectorContext smartCtx = BuildSmartSelectorContext(
                                        dirSnap, gameMode, gameState, finishLine, nullptr, now);
                                    const SmartSwitchDecision smartDec = EvaluateSmartProactiveSwitch(smartCtx);
                                    if (smartDec.bShouldSwitch &&
                                        smartDec.Tier == ESmartSwitchTier::Tier2_EventSpotlight &&
                                        MemoryHelpers::IsValidLiveUObject(smartDec.Pick.Marble))
                                    {
                                        g_CineCam.lastSmartPickSummary = smartDec.Pick.ReasonSummary;
                                        g_CineCam.lastObservedFinishedCount = curFinishedCount;
                                        StopNativeDirector(playerController);
                                        g_CineCam.bUsingNativeDirector = false;
                                        g_CineCam.bDirectorRecoveryToChase = false;
                                        ResetConsecutiveDeathStreak();
                                        SwitchToMarbleSmooth(
                                            playerController,
                                            smartDec.Pick.Marble,
                                            0.85f,
                                            smartDec.ReasonTag.c_str(),
                                            true);
                                        return;
                                    }
                                }
                            }
                        }

                        {
                            SDK::AMarble* prevTracked = g_CineCam.lastTrackedDirectorMarble.GetIfValid();
                            const std::string prevTrackedName = g_CineCam.lastTrackedDirectorMarbleName;
                            if (!prevTrackedName.empty())
                            {
                                if (WasMarbleLikelyFinished(
                                        prevTrackedName,
                                        prevTracked,
                                        g_CineCam.lastTrackedDirectorMarbleLastTrackLeftM,
                                        gameMode,
                                        gameState,
                                        finishLine))
                                {
                                    ResetConsecutiveDeathStreak();
                                    g_CineCam.lastTrackedDirectorMarble.Reset();
                                    g_CineCam.lastTrackedDirectorMarbleName.clear();
                                    g_CineCam.lastTrackedDirectorMarbleLastTrackLeftM = -1.0f;
                                }
                                else if (!MemoryHelpers::IsValidLiveUObject(prevTracked) || IsMarbleDeadOrInvalid(prevTracked))
                                {
                                    const int streak = RecordFocusedMarbleDeath(prevTracked, prevTrackedName);
                                    g_CineCam.lastTrackedDirectorMarble.Reset();
                                    g_CineCam.lastTrackedDirectorMarbleName.clear();
                                    g_CineCam.lastTrackedDirectorMarbleLastTrackLeftM = -1.0f;
                                    if (streak >= kConsecutiveDeathsForceOutOfGroup)
                                    {
                                        if (ForceOutOfGroupDeathEscape(playerController, gameMode, gameState, finishLine, prevTracked))
                                            return;
                                    }
                                }
                            }

                            SDK::AMarble* curWatched = g_CineCam.bDirectorSpringActive
                                ? g_CineCam.springTargetMarble.GetIfValid()
                                : g_CineCam.lastObservedDirectorMarble.GetIfValid();
                            if (MemoryHelpers::IsValidLiveUObject(curWatched) &&
                                !IsMarbleDeadOrInvalid(curWatched) &&
                                !IsMarbleFinished(curWatched, gameMode, gameState, finishLine))
                            {
                                g_CineCam.lastTrackedDirectorMarble.Store(curWatched);
                                g_CineCam.lastTrackedDirectorMarbleName = ExtractMarbleNameUtf8(curWatched);
                                g_CineCam.lastTrackedDirectorMarbleLastTrackLeftM = GetMarbleTrackDistanceLeftSafe(curWatched);
                            }
                        }

                        // A. Transparent-aware opaque obstacle detection (Funnel/Hopper, Plinko, Tunnel).
                        //    Transparent glass/translucent elements are ignored automatically so no recovery triggers for them.
                        LocalObstacleInfo obstacle{};
                        if (primaryMarble)
                        {
                            obstacle = DetectLocalObstacle(primaryMarble, aliveMarbles, metrics);
                            g_CineCam.lastObstacleInfo = obstacle;
                        }

                        if (obstacle.kind != ETrackObstacleKind::None)
                        {
                            g_CineCam.directorSpringClearSince = {};
                            if (g_CineCam.bDirectorSpringActive)
                            {
                                // Allow seamless switching between obstacle modes (e.g. TunnelInterior -> TunnelExit -> FunnelHopper).
                                if (g_CineCam.activeObstacleKind != obstacle.kind)
                                {
                                    EnterDirectorSpringOverride(director, playerController, primaryMarble, obstacle.kind, customDistMult, now, obstacle.debugTag.c_str());
                                }
                            }
                            else
                            {
                                const bool bInReentryCooldown =
                                    (g_CineCam.lastExitedObstacleKind == obstacle.kind) &&
                                    (g_CineCam.springLastExitTime != std::chrono::steady_clock::time_point{}) &&
                                    ((now - g_CineCam.springLastExitTime) < std::chrono::milliseconds(1500));
                                const bool bAlreadyOccluded = (g_CineCam.directorBlockedSince != std::chrono::steady_clock::time_point{});

                                if (!bInReentryCooldown || bAlreadyOccluded)
                                {
                                    if (g_CineCam.pendingObstacleKind == obstacle.kind)
                                    {
                                        g_CineCam.pendingObstacleStreak++;
                                    }
                                    else
                                    {
                                        g_CineCam.pendingObstacleKind = obstacle.kind;
                                        g_CineCam.pendingObstacleStreak = 1;
                                    }

                                    // Require 4 consecutive scans (~600ms) on clear track to prevent false positives,
                                    // or 2 consecutive scans (~300ms) if the live camera view is already blocked by an opaque hit.
                                    // Also wait for any active transition + overhead to finish unless currently occluded.
                                    const int requiredStreak = bAlreadyOccluded ? 2 : 4;
                                    if (g_CineCam.pendingObstacleStreak >= requiredStreak &&
                                        (bAlreadyOccluded || GetRemainingTransitionLockMs(now) == 0))
                                    {
                                        SDK::AMarble* springAnchor = viewedDirectorMarble ? viewedDirectorMarble : primaryMarble;
                                        EnterDirectorSpringOverride(director, playerController, springAnchor, obstacle.kind, customDistMult, now, obstacle.debugTag.c_str());
                                    }
                                }
                            }
                        }
                        else
                        {
                            g_CineCam.pendingObstacleKind = ETrackObstacleKind::None;
                            g_CineCam.pendingObstacleStreak = 0;

                            if (g_CineCam.bDirectorSpringActive &&
                                g_CineCam.activeObstacleKind != ETrackObstacleKind::BlockedSpring &&
                                g_CineCam.activeObstacleKind != ETrackObstacleKind::DynamicOrbit)
                            {
                                const auto springElapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                                    now - g_CineCam.directorSpringEnteredAt).count();
                                if (springElapsedMs >= 1800)
                                {
                                    if (g_CineCam.directorSpringClearSince == std::chrono::steady_clock::time_point{})
                                    {
                                        g_CineCam.directorSpringClearSince = now;
                                    }
                                    else if ((now - g_CineCam.directorSpringClearSince) >= std::chrono::milliseconds(900))
                                    {
                                        ExitDirectorSpringOverride(director, customDistMult, now);
                                    }
                                }
                            }
                        }

                        // B. While native director is driving (not in dynamic spring override):
                        //    handle Finish lingering, opaque-only 1000ms blocked-view detection, and high/cinematic style rotation.
                        if (!g_CineCam.bDirectorSpringActive)
                        {
                            const auto shot = director->GetActiveShot();
                            const int shotInt = static_cast<int>(shot);
                            if (shotInt != g_CineCam.lastLoggedShot)
                            {
                                g_CineCam.lastLoggedShot = shotInt;
                                MarkCameraTransitionStarted(now, 1150);
                                Logger::Printf("[Camera] Director shot -> %s (style=%s)\n",
                                    AutoCameraShotTypeToString(shot),
                                    DirectorStyleToString(g_CineCam.activeDirectorStyle));

                                // Track rapid shot-flip churn once players start crossing the finish line
                                // (native Leader/Pack shots thrash every 150-400ms as consecutive leaders finish).
                                if (curFinishedCount > 0)
                                {
                                    if (g_CineCam.directorShotChangeWindowStart == std::chrono::steady_clock::time_point{} ||
                                        (now - g_CineCam.directorShotChangeWindowStart) > std::chrono::milliseconds(3500))
                                    {
                                        g_CineCam.directorShotChangeWindowStart = now;
                                        g_CineCam.directorShotChangesInWindow = 1;
                                    }
                                    else
                                    {
                                        g_CineCam.directorShotChangesInWindow++;
                                    }
                                }
                                else
                                {
                                    g_CineCam.directorShotChangeWindowStart = {};
                                    g_CineCam.directorShotChangesInWindow = 0;
                                }
                            }

                            // B0. Post-first-finisher churn breaker:
                            //     Once marbles are pouring across the finish line and the native director starts rapidly
                            //     flipping Leader <-> Pack <-> Finish shots, smoothly hand off to a runway-safe racer
                            //     further back on the track so the camera doesn't stutter across consecutive finishers.
                            if (curFinishedCount > 0 &&
                                g_CineCam.directorShotChangesInWindow >= 4 &&
                                (g_CineCam.lastFinishChurnEscapeTime == std::chrono::steady_clock::time_point{} ||
                                 (now - g_CineCam.lastFinishChurnEscapeTime) >= std::chrono::seconds(8)))
                            {
                                if (SDK::AMarble* runwaySafeRacer = PickRandomAliveMarble(gameMode, gameState, finishLine, nullptr, true))
                                {
                                    const float safeLeftM = GetMarbleTrackDistanceLeftSafe(runwaySafeRacer);
                                    const std::string safeName = ExtractMarbleNameUtf8(runwaySafeRacer);
                                    Logger::Printf("[Camera] Finish-line churn detected (finished=%d, shotFlips=%d); switching to runway-safe racer %s (%.0fm left).\n",
                                        curFinishedCount,
                                        g_CineCam.directorShotChangesInWindow,
                                        safeName.empty() ? runwaySafeRacer->GetName().c_str() : safeName.c_str(),
                                        safeLeftM >= 0.0f ? safeLeftM : 0.0f);
                                    g_CineCam.directorShotChangesInWindow = 0;
                                    g_CineCam.directorShotChangeWindowStart = {};
                                    g_CineCam.lastFinishChurnEscapeTime = now;
                                    g_CineCam.lastObservedFinishedCount = curFinishedCount;
                                    StopNativeDirector(playerController);
                                    g_CineCam.bUsingNativeDirector = false;
                                    g_CineCam.bDirectorRecoveryToChase = false;
                                    ResetConsecutiveDeathStreak();
                                    SwitchToMarbleSmooth(playerController, runwaySafeRacer, 0.90f, "post-finish pack follow", true);
                                    return;
                                }
                            }

                            // B1. Don't linger on Finish/FinishOverview while alive racers are still racing.
                            const bool bIsFinishShot =
                                (shot == SDK::ERaceAutoCameraShotType::Finish ||
                                 shot == SDK::ERaceAutoCameraShotType::FinishOverview);
                            if (bIsFinishShot && !aliveMarbles.empty())
                            {
                                if (g_CineCam.directorFinishShotSince == std::chrono::steady_clock::time_point{})
                                {
                                    g_CineCam.directorFinishShotSince = now;
                                }
                                const auto finishElapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                                    now - g_CineCam.directorFinishShotSince).count();

                                if (finishElapsedMs >= 1800 &&
                                    (g_CineCam.directorLastReplanTime == std::chrono::steady_clock::time_point{} ||
                                     (now - g_CineCam.directorLastReplanTime) >= std::chrono::milliseconds(1800)))
                                {
                                    g_CineCam.directorLastReplanTime = now;
                                    if (finishElapsedMs >= 3600)
                                    {
                                        director->PresentationSeed += 1;
                                    }
                                    director->ForceReplan();
                                    MarkCameraTransitionStarted(now, 1050);
                                    Logger::Printf("[Camera] Director lingering on %s with %zu alive player(s); smoothly replanning.\n",
                                        AutoCameraShotTypeToString(shot), aliveMarbles.size());
                                }
                            }
                            else
                            {
                                g_CineCam.directorFinishShotSince = {};
                            }

                            // B2. Transparent-aware opaque sightline check (1000ms threshold).
                            SDK::FVector dirCamLoc{};
                            bool bHasDirCamLoc = false;
                            SDK::UCameraComponent* dirCamComp = director->GetDirectorCameraComponent();
                            if (MemoryHelpers::IsValidLiveUObject(dirCamComp))
                            {
                                dirCamLoc = dirCamComp->K2_GetComponentLocation();
                                bHasDirCamLoc = std::isfinite(dirCamLoc.X) && std::isfinite(dirCamLoc.Y) && std::isfinite(dirCamLoc.Z);
                            }
                            else if (MemoryHelpers::IsValidLiveUObject(playerController->PlayerCameraManager))
                            {
                                dirCamLoc = playerController->PlayerCameraManager->GetCameraLocation();
                                bHasDirCamLoc = std::isfinite(dirCamLoc.X) && std::isfinite(dirCamLoc.Y) && std::isfinite(dirCamLoc.Z);
                            }

                            if (bHasDirCamLoc && !aliveMarbles.empty())
                            {
                                SDK::AMarble* closestMarbles[3] = { nullptr, nullptr, nullptr };
                                double closestDistSq[3] = { 1e30, 1e30, 1e30 };
                                for (SDK::AMarble* m : aliveMarbles)
                                {
                                    const SDK::FVector mLoc = GetMarbleWorldLocationSafe(m);
                                    if (!std::isfinite(mLoc.X) || !std::isfinite(mLoc.Y) || !std::isfinite(mLoc.Z))
                                        continue;
                                    const double dx = mLoc.X - dirCamLoc.X;
                                    const double dy = mLoc.Y - dirCamLoc.Y;
                                    const double dz = mLoc.Z - dirCamLoc.Z;
                                    const double dSq = dx * dx + dy * dy + dz * dz;
                                    for (int k = 0; k < 3; ++k)
                                    {
                                        if (dSq < closestDistSq[k])
                                        {
                                            for (int sIdx = 2; sIdx > k; --sIdx)
                                            {
                                                closestDistSq[sIdx] = closestDistSq[sIdx - 1];
                                                closestMarbles[sIdx] = closestMarbles[sIdx - 1];
                                            }
                                            closestDistSq[k] = dSq;
                                            closestMarbles[k] = m;
                                            break;
                                        }
                                    }
                                }

                                bool bAnyVisible = false;
                                int tested = 0;
                                for (int k = 0; k < 3; ++k)
                                {
                                    if (!closestMarbles[k])
                                        continue;
                                    tested++;
                                    const SDK::FVector mLoc = GetMarbleWorldLocationSafe(closestMarbles[k]);
                                    if (ProbeCameraSightline(closestMarbles[k], mLoc, dirCamLoc, nullptr))
                                    {
                                        bAnyVisible = true;
                                        break;
                                    }
                                }

                                if (tested > 0 && !bAnyVisible)
                                {
                                    g_CineCam.directorClearSince = {};
                                    if (g_CineCam.directorBlockedSince == std::chrono::steady_clock::time_point{})
                                    {
                                        g_CineCam.directorBlockedSince = now;
                                    }
                                    const auto blockedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                                        now - g_CineCam.directorBlockedSince).count();

                                    if (blockedMs >= kDirectorBlockedReplanMs)
                                    {
                                        if (g_CineCam.directorBlockedReplanCount == 0 &&
                                            (g_CineCam.directorLastReplanTime == std::chrono::steady_clock::time_point{} ||
                                             (now - g_CineCam.directorLastReplanTime) >= std::chrono::milliseconds(kDirectorReplanCooldownMs)))
                                        {
                                            g_CineCam.directorLastReplanTime = now;
                                            g_CineCam.directorBlockedReplanCount = 1;
                                            g_CineCam.bDirectorInBlockedRecovery = true;
                                            if (g_CineCam.activeDirectorStyle != ECinematicDirectorStyle::ClearanceRecovery)
                                            {
                                                g_CineCam.prevDirectorStyle = g_CineCam.activeDirectorStyle;
                                                g_CineCam.activeDirectorStyle = ECinematicDirectorStyle::ClearanceRecovery;
                                                g_CineCam.directorStyleChangedAt = now;
                                            }
                                            ConfigureDirectorSettings(director, customDistMult, ECinematicDirectorStyle::ClearanceRecovery, true);
                                            director->PresentationSeed += 3;
                                            director->ForceReplan();
                                            MarkCameraTransitionStarted(now, 1050);
                                            Logger::Printf("[Camera] Director view blocked for %lldms (shot=%s); smoothly replanning (ClearanceRecovery).\n",
                                                static_cast<long long>(blockedMs),
                                                AutoCameraShotTypeToString(shot));
                                        }
                                        else if (blockedMs >= kDirectorBlockedSeedRecoveryMs)
                                        {
                                            // At >= 1750ms: immediately seed a verified clear vantage and smoothly hand off to dynamic spring escape.
                                            bool bFoundFullyClear = false;
                                            if (closestMarbles[0] &&
                                                TrySeedUnblockedDirectorView(director, closestMarbles[0], dirCamLoc, customDistMult, bFoundFullyClear))
                                            {
                                                director->PresentationSeed += 5;
                                                director->ForceReplan();
                                                Logger::Printf("[Camera] Director view blocked for %lldms (shot=%s); seeded clear vantage & replanned.\n",
                                                    static_cast<long long>(blockedMs),
                                                    AutoCameraShotTypeToString(shot));
                                            }
                                            EnterDirectorSpringOverride(
                                                director,
                                                playerController,
                                                closestMarbles[0] ? closestMarbles[0] : primaryMarble,
                                                ETrackObstacleKind::BlockedSpring,
                                                customDistMult,
                                                now,
                                                "opaque-block-escape");
                                        }
                                    }
                                }
                                else
                                {
                                    g_CineCam.directorBlockedSince = {};
                                    g_CineCam.directorBlockedReplanCount = 0;
                                    if (g_CineCam.bDirectorInBlockedRecovery)
                                    {
                                        if (g_CineCam.directorClearSince == std::chrono::steady_clock::time_point{})
                                        {
                                            g_CineCam.directorClearSince = now;
                                        }
                                        else if ((now - g_CineCam.directorClearSince) >= std::chrono::milliseconds(1200))
                                        {
                                            g_CineCam.bDirectorInBlockedRecovery = false;
                                            g_CineCam.directorClearSince = {};
                                        }
                                    }
                                }
                                // B2b. Direct camera-body collision detection (> CameraCollisionRecoveryMs) for getting stuck on map pieces.
                                if (!g_CineCam.bDirectorSpringActive)
                                {
                                    SDK::AMarble* colRefMarble = closestMarbles[0] ? closestMarbles[0] : primaryMarble;
                                    std::string colHitName;
                                    SDK::FVector colHitNormal{ 0.0, 0.0, 1.0 };
                                    const bool bBodyColliding = colRefMarble &&
                                        ProbeCameraBodyCollision(
                                            colRefMarble,
                                            dirCamLoc,
                                            GetMarbleWorldLocationSafe(colRefMarble),
                                            &colHitName,
                                            &colHitNormal);

                                    const SDK::FRaceAutoCameraTelemetry dirTelemetry = director->GetTelemetry();
                                    const int curTelColFrames = dirTelemetry.CollisionHoldFrames + dirTelemetry.CollisionAdjustedFrames;
                                    bool bTelemetryColliding = false;
                                    if (g_CineCam.bHasPrevDirectorTelemetry && curTelColFrames > g_CineCam.prevDirectorTelemetryCollisionFrames)
                                    {
                                        bTelemetryColliding = true;
                                        if (colHitName.empty())
                                            colHitName = "director_collision_hold";
                                        // Immediately force a full rescan in case a dynamic actor/obstacle reset its collision profile.
                                        DisableWorldCameraCollision(SDK::UWorld::GetWorld(), playerController, director, true);
                                        ConfigureDirectorSettings(director, customDistMult, g_CineCam.activeDirectorStyle, true);
                                    }
                                    g_CineCam.prevDirectorTelemetryCollisionFrames = curTelColFrames;
                                    g_CineCam.bHasPrevDirectorTelemetry = true;

                                    if (bBodyColliding || bTelemetryColliding)
                                    {
                                        g_CineCam.cameraCollisionClearSince = {};
                                        if (!colHitName.empty())
                                            g_CineCam.lastCollisionHitName = colHitName;
                                        if (g_CineCam.cameraCollisionSince == std::chrono::steady_clock::time_point{})
                                        {
                                            g_CineCam.cameraCollisionSince = now;
                                        }

                                        const auto collidingMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                                            now - g_CineCam.cameraCollisionSince).count();
                                        const int64_t thresholdMs = GetCameraCollisionRecoveryMs();
                                        const bool bCooldownReady =
                                            (g_CineCam.lastCollisionRecoveryTime == std::chrono::steady_clock::time_point{}) ||
                                            ((now - g_CineCam.lastCollisionRecoveryTime) >= std::chrono::milliseconds(kCameraCollisionRecoveryCooldownMs));

                                        if (collidingMs >= thresholdMs && bCooldownReady)
                                        {
                                            g_CineCam.lastCollisionRecoveryTime = now;
                                            const char* hitLabel = g_CineCam.lastCollisionHitName.empty()
                                                ? "map_piece"
                                                : g_CineCam.lastCollisionHitName.c_str();

                                            Logger::Printf("[Camera] Camera collision with map piece detected for %lldms (hit=%s, shot=%s); initiating recovery.\n",
                                                static_cast<long long>(collidingMs),
                                                hitLabel,
                                                AutoCameraShotTypeToString(shot));

                                            bool bSeededClear = false;
                                            if (g_CineCam.collisionRecoveryStreak == 0 && colRefMarble)
                                            {
                                                bool bFoundFullyClear = false;
                                                if (TrySeedUnblockedDirectorView(director, colRefMarble, dirCamLoc, customDistMult, bFoundFullyClear))
                                                {
                                                    if (g_CineCam.activeDirectorStyle != ECinematicDirectorStyle::ClearanceRecovery)
                                                    {
                                                        g_CineCam.prevDirectorStyle = g_CineCam.activeDirectorStyle;
                                                        g_CineCam.activeDirectorStyle = ECinematicDirectorStyle::ClearanceRecovery;
                                                        g_CineCam.directorStyleChangedAt = now;
                                                    }
                                                    g_CineCam.bDirectorInBlockedRecovery = true;
                                                    ConfigureDirectorSettings(director, customDistMult, ECinematicDirectorStyle::ClearanceRecovery, true);
                                                    director->PresentationSeed += 5;
                                                    director->ForceReplan();
                                                    MarkCameraTransitionStarted(now, 1050);
                                                    bSeededClear = true;
                                                }
                                            }

                                            g_CineCam.collisionRecoveryStreak++;
                                            if (!bSeededClear)
                                            {
                                                EnterDirectorSpringOverride(
                                                    director,
                                                    playerController,
                                                    colRefMarble,
                                                    ETrackObstacleKind::BlockedSpring,
                                                    customDistMult,
                                                    now,
                                                    "map-collision-recovery");
                                                g_CineCam.cameraCollisionSince = {};
                                                g_CineCam.collisionRecoveryStreak = 0;
                                            }
                                        }
                                    }
                                    else if (g_CineCam.cameraCollisionSince != std::chrono::steady_clock::time_point{})
                                    {
                                        if (g_CineCam.cameraCollisionClearSince == std::chrono::steady_clock::time_point{})
                                        {
                                            g_CineCam.cameraCollisionClearSince = now;
                                        }
                                        else if ((now - g_CineCam.cameraCollisionClearSince) >= std::chrono::milliseconds(kCameraCollisionClearGraceMs))
                                        {
                                            g_CineCam.cameraCollisionSince = {};
                                            g_CineCam.cameraCollisionClearSince = {};
                                            g_CineCam.collisionRecoveryStreak = 0;
                                            g_CineCam.lastCollisionHitName.clear();
                                        }
                                    }
                                }
                            }

                            // B3. Dynamic cinematic style controller (includes HighCrane, SkylineAerial, TopDownOverview, CornerSweep, DuelTight, etc.)
                            //     plus periodic live DynamicOrbit drone sweeps so camera rotation is continuously dynamic!
                            if (!g_CineCam.bDirectorSpringActive && !aliveMarbles.empty() &&
                                (g_CineCam.directorLastStyleEval == std::chrono::steady_clock::time_point{} ||
                                 (now - g_CineCam.directorLastStyleEval) >= std::chrono::milliseconds(300)))
                            {
                                g_CineCam.directorLastStyleEval = now;
                                const ECinematicDirectorStyle desiredStyle = SelectDirectorStyle(metrics, now);

                                if (desiredStyle != g_CineCam.activeDirectorStyle)
                                {
                                    if (g_CineCam.activeDirectorStyle != ECinematicDirectorStyle::ClearanceRecovery &&
                                        g_CineCam.activeDirectorStyle != ECinematicDirectorStyle::DropDive)
                                    {
                                        g_CineCam.prevDirectorStyle = g_CineCam.activeDirectorStyle;
                                    }
                                    g_CineCam.activeDirectorStyle = desiredStyle;
                                    g_CineCam.directorStyleChangedAt = now;
                                    g_CineCam.directorStyleSwitchesSinceOrbit++;
                                    ConfigureDirectorSettings(director, customDistMult, desiredStyle, true);

                                    // Every 3 open-track style cycles (when sky is open and transition lock is clear),
                                    // weave in a smooth live DynamicOrbit sweep.
                                    const bool bTransitionClear = (GetRemainingTransitionLockMs(now) == 0);
                                    const bool bOpenSkyForOrbit = bTransitionClear &&
                                        !obstacle.bHasOpaqueCeiling &&
                                        obstacle.opaqueSideHits == 0 &&
                                        g_CineCam.elapsedSec >= 12.0f &&
                                        desiredStyle != ECinematicDirectorStyle::ClearanceRecovery &&
                                        desiredStyle != ECinematicDirectorStyle::DropDive &&
                                        g_CineCam.directorStyleSwitchesSinceOrbit >= 3;

                                    if (bOpenSkyForOrbit)
                                    {
                                        g_CineCam.directorStyleSwitchesSinceOrbit = 0;
                                        SDK::AMarble* orbitAnchor = viewedDirectorMarble ? viewedDirectorMarble : primaryMarble;
                                        EnterDirectorSpringOverride(
                                            director,
                                            playerController,
                                            orbitAnchor,
                                            ETrackObstacleKind::DynamicOrbit,
                                            customDistMult,
                                            now,
                                            "dynamic-orbital-sweep");
                                    }
                                    else
                                    {
                                        // Only force a replan when no camera transition is currently mid-flight;
                                        // otherwise apply the new style settings passively so the current blend finishes cleanly.
                                        if (bTransitionClear)
                                        {
                                            static constexpr int kSeedSteps[] = { 3, 5, 7, 11 };
                                            const int seedStep = kSeedSteps[g_CineCam.directorSeedCycle++ % 4];
                                            director->PresentationSeed += seedStep;
                                            director->ForceReplan();
                                            MarkCameraTransitionStarted(now, 1150);
                                        }

                                        Logger::Printf("[Camera] Style -> %s (speed=%.1fm/s, turn=%.0fdeg/s, velZ=%.0f, gap=%.1fm, alive=%d)\n",
                                            DirectorStyleToString(desiredStyle),
                                            metrics.leaderSpeedMps,
                                            metrics.leaderYawRateDegPerSec,
                                            metrics.minVelZ,
                                            metrics.leadGapMeters,
                                            metrics.aliveCount);
                                    }
                                }
                            }
                        }
                        else if (g_CineCam.activeObstacleKind == ETrackObstacleKind::DynamicOrbit)
                        {
                            // Hold the smooth live DynamicOrbit sweep for ~6.0s (or exit immediately on sudden drops/final stretch).
                            const auto orbitElapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                                now - g_CineCam.directorSpringEnteredAt).count();
                            if (orbitElapsedMs >= 6000 || metrics.bIsDropping || metrics.bIsFinalStretch)
                            {
                                g_CineCam.activeDirectorStyle = metrics.bIsDropping
                                    ? ECinematicDirectorStyle::DropDive
                                    : (metrics.bIsFinalStretch ? ECinematicDirectorStyle::FinalSprint : ECinematicDirectorStyle::HighCrane);
                                ExitDirectorSpringOverride(director, customDistMult, now);
                            }
                        }
                        else if (g_CineCam.activeObstacleKind == ETrackObstacleKind::BlockedSpring)
                        {
                            // In general BlockedSpring escape mode: return smoothly to Broadcast Director after >= 2.8s once open sky returns.
                            const auto springElapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                                now - g_CineCam.directorSpringEnteredAt).count();
                            if (springElapsedMs >= 2800 && !obstacle.bHasOpaqueCeiling && obstacle.opaqueSideHits <= 1)
                            {
                                if (g_CineCam.directorSpringClearSince == std::chrono::steady_clock::time_point{})
                                {
                                    g_CineCam.directorSpringClearSince = now;
                                }
                                else if ((now - g_CineCam.directorSpringClearSince) >= std::chrono::milliseconds(900))
                                {
                                    g_CineCam.activeDirectorStyle = ECinematicDirectorStyle::HighCrane;
                                    ExitDirectorSpringOverride(director, customDistMult, now);
                                }
                            }
                            else
                            {
                                g_CineCam.directorSpringClearSince = {};
                            }
                        }
                        // C. Update sightline & target marble cache on the 150ms watchdog while in dynamic spring override
                        //    (ensures per-frame spring stepping does ZERO raycasts and ZERO heavy UObject scans).
                        if (g_CineCam.bDirectorSpringActive)
                        {
                            // Strictly enforce player-switch cooldown + transition overhead: NEVER switch springTargetMarble
                            // while GetRemainingPlayerSwitchDelayMs(now) > 0 (even if the previous marble just finished/died
                            // at the finish line, hold the spring camera smoothly until the cooldown elapses!).
                            SDK::AMarble* currentSpringMarble = g_CineCam.springTargetMarble.GetIfValid();
                            const bool bCurrentSpringValid =
                                MemoryHelpers::IsValidLiveUObject(currentSpringMarble) &&
                                !IsMarbleDeadOrInvalid(currentSpringMarble) &&
                                !IsMarbleFinished(currentSpringMarble, gameMode, gameState, finishLine);

                            SDK::AMarble* chosenSpringMarble = currentSpringMarble;
                            const bool bCooldownReady = (GetRemainingPlayerSwitchDelayMs(now) == 0);

                            if (!bCurrentSpringValid)
                            {
                                if (bCooldownReady)
                                {
                                    // Prefer an alive marble in the current placement group that isn't already 0-15m from finishing
                                    // so we don't chain-switch across consecutive finishers every few seconds.
                                    SDK::AMarble* replacement = nullptr;
                                    InternalPlacementSnapshot snap{};
                                    if (UpdateInternalPlacementList(&snap, false) && snap.bValid)
                                    {
                                        const bool bHasGroup = (g_CineCam.groupMinRank >= kMinPlacementRank &&
                                            g_CineCam.groupMaxRank >= g_CineCam.groupMinRank);
                                        for (const auto& entry : snap.Entries)
                                        {
                                            if (entry.bFinished || entry.bEliminated)
                                                continue;
                                            if (bHasGroup && (entry.Rank < g_CineCam.groupMinRank || entry.Rank > g_CineCam.groupMaxRank))
                                                continue;
                                            if (!HasSafeFinishRunway(entry.Marble, entry.TrackDistanceLeftMeters))
                                                continue;
                                            SDK::AMarble* m = entry.Marble;
                                            if (MemoryHelpers::IsValidLiveUObject(m) &&
                                                m != currentSpringMarble &&
                                                !IsMarbleDeadOrInvalid(m) &&
                                                !IsMarbleFinished(m, gameMode, gameState, finishLine))
                                            {
                                                replacement = m;
                                                break;
                                            }
                                        }
                                    }
                                    if (!replacement)
                                    {
                                        replacement = PickRandomAliveMarbleInCurrentGroup(gameMode, gameState, finishLine, currentSpringMarble, true);
                                    }
                                    chosenSpringMarble = replacement ? replacement : primaryMarble;
                                }
                                else
                                {
                                    // Cooldown is still active: keep holding current spring pose without switching marbles yet.
                                    chosenSpringMarble = nullptr;
                                }
                            }
                            else if (currentSpringMarble != primaryMarble &&
                                     bCooldownReady &&
                                     g_CineCam.activeObstacleKind != ETrackObstacleKind::BlockedSpring &&
                                     g_CineCam.activeObstacleKind != ETrackObstacleKind::DynamicOrbit)
                            {
                                chosenSpringMarble = primaryMarble;
                            }

                            if (chosenSpringMarble)
                            {
                                std::string springTargetName = ExtractMarbleNameUtf8(chosenSpringMarble);
                                if (springTargetName.empty())
                                {
                                    springTargetName = chosenSpringMarble->GetName();
                                }
                                SwitchCooldownInfo springSwitchInfo{};
                                bool bHasSpringSwitchInfo = false;
                                if (currentSpringMarble != chosenSpringMarble)
                                {
                                    const std::string prevSpringName = MemoryHelpers::IsValidLiveUObject(currentSpringMarble)
                                        ? ExtractMarbleNameUtf8(currentSpringMarble)
                                        : g_CineCam.lastLoggedViewedPlayer;
                                    g_CineCam.springTargetMarble.Store(chosenSpringMarble);
                                    RecordPlayerSwitchAndApplyCooldown(
                                        currentSpringMarble,
                                        prevSpringName,
                                        chosenSpringMarble,
                                        springTargetName,
                                        now,
                                        900,
                                        &springSwitchInfo);
                                    bHasSpringSwitchInfo = true;
                                }
                                else
                                {
                                    SyncPlacementGroupToMarble(chosenSpringMarble, springTargetName);
                                }
                                const std::string modeLabel = std::string("spring:") + TrackObstacleKindToString(g_CineCam.activeObstacleKind);
                                LogCameraPlayerSwitch(
                                    springTargetName,
                                    chosenSpringMarble,
                                    modeLabel.c_str(),
                                    false,
                                    bHasSpringSwitchInfo ? &springSwitchInfo : nullptr);

                                // Check if the spring camera lens itself is colliding with a map piece for > CameraCollisionRecoveryMs.
                                std::string springColHit;
                                SDK::FVector springColNormal{ 0.0, 0.0, 1.0 };
                                const bool bSpringColliding = ProbeCameraBodyCollision(
                                    chosenSpringMarble,
                                    g_CineCam.springPos,
                                    GetMarbleWorldLocationSafe(chosenSpringMarble),
                                    &springColHit,
                                    &springColNormal);

                                if (bSpringColliding)
                                {
                                    g_CineCam.cameraCollisionClearSince = {};
                                    if (!springColHit.empty())
                                        g_CineCam.lastCollisionHitName = springColHit;
                                    if (g_CineCam.cameraCollisionSince == std::chrono::steady_clock::time_point{})
                                    {
                                        g_CineCam.cameraCollisionSince = now;
                                    }

                                    const auto collidingMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                                        now - g_CineCam.cameraCollisionSince).count();
                                    const bool bCollisionRecoveryReady =
                                        (g_CineCam.lastCollisionRecoveryTime == std::chrono::steady_clock::time_point{}) ||
                                        ((now - g_CineCam.lastCollisionRecoveryTime) >= std::chrono::milliseconds(kCameraCollisionRecoveryCooldownMs));

                                    if (collidingMs >= GetCameraCollisionRecoveryMs() && bCollisionRecoveryReady)
                                    {
                                        g_CineCam.lastCollisionRecoveryTime = now;
                                        g_CineCam.cameraCollisionSince = {};
                                        const char* hitLabel = g_CineCam.lastCollisionHitName.empty()
                                            ? "map_piece"
                                            : g_CineCam.lastCollisionHitName.c_str();
                                        Logger::Printf("[Camera] Spring camera collision with map piece detected for %lldms (hit=%s, mode=%s); initiating recovery.\n",
                                            static_cast<long long>(collidingMs),
                                            hitLabel,
                                            TrackObstacleKindToString(g_CineCam.activeObstacleKind));

                                        // Gently depenetrate out of the map piece surface and force a fresh collision-free escape angle.
                                        if (std::isfinite(springColNormal.X) && std::isfinite(springColNormal.Y) && std::isfinite(springColNormal.Z))
                                        {
                                            g_CineCam.springPos.X += springColNormal.X * 45.0;
                                            g_CineCam.springPos.Y += springColNormal.Y * 45.0;
                                            g_CineCam.springPos.Z += springColNormal.Z * 45.0 + 25.0;
                                        }
                                        g_CineCam.bHasSpringBlockedTarget = false;
                                        g_CineCam.springLastBlockedSearchTime = {};
                                        if (g_CineCam.activeObstacleKind != ETrackObstacleKind::BlockedSpring)
                                        {
                                            EnterDirectorSpringOverride(
                                                director,
                                                playerController,
                                                chosenSpringMarble,
                                                ETrackObstacleKind::BlockedSpring,
                                                customDistMult,
                                                now,
                                                "map-collision-recovery");
                                        }
                                    }
                                }
                                else if (g_CineCam.cameraCollisionSince != std::chrono::steady_clock::time_point{})
                                {
                                    if (g_CineCam.cameraCollisionClearSince == std::chrono::steady_clock::time_point{})
                                    {
                                        g_CineCam.cameraCollisionClearSince = now;
                                    }
                                    else if ((now - g_CineCam.cameraCollisionClearSince) >= std::chrono::milliseconds(kCameraCollisionClearGraceMs))
                                    {
                                        g_CineCam.cameraCollisionSince = {};
                                        g_CineCam.cameraCollisionClearSince = {};
                                        g_CineCam.lastCollisionHitName.clear();
                                    }
                                }

                                UpdateSpringSightlineCache(chosenSpringMarble, obstacle, customDistMult, now);
                            }
                            else if (bCooldownReady && aliveMarbles.empty())
                            {
                                ExitDirectorSpringOverride(director, customDistMult, now);
                            }
                        }
                    }

                    // 2. Fallback spring step if the high-frequency frame pacer hasn't ticked in > 12ms.
                    if (g_CineCam.bDirectorSpringActive)
                    {
                        g_CineCam.springCustomDistMult = customDistMult;
                        const bool bFastTickStale =
                            (g_CineCam.springLastStepTime == std::chrono::steady_clock::time_point{}) ||
                            ((now - g_CineCam.springLastStepTime) >= std::chrono::milliseconds(12));
                        if (bFastTickStale)
                        {
                            StepDirectorSpringFromFastTick();
                        }
                    }
                }
                g_CineCam.lastObservedFinishedCount = curFinishedCount;
                return;
            }

            // Director stopped (e.g. user manually switched target); seamlessly hand off to chase camera.
            Logger::Printf("[Camera] Broadcast director stopped; handing off to marble chase camera.\n");
            RestoreDirectorSettings();
            g_CineCam.bUsingNativeDirector = false;
            g_CineCam.lastReacquireAttempt = {};
        }

        // If we temporarily dropped into chase camera for director recovery, resume the broadcast director once clear.
        if (g_CineCam.bDirectorRecoveryToChase &&
            !g_CineCam.bOcclusionOverrideActive &&
            now >= g_CineCam.directorRecoveryResumeAt)
        {
            std::string resumedShot;
            if (TryStartNativeDirector(playerController, customDistMult, &resumedShot))
            {
                RestoreBoomOnLastMarble(false);
                g_CineCam.blendingFromMarble.Reset();
                if (g_CineCam.bAppliedCinePreset)
                {
                    ApplyCineLookPresetSafe(SDK::ECineCameraLookPreset::Off, false);
                    g_CineCam.bAppliedCinePreset = false;
                }
                Logger::Printf("[Camera] Resumed broadcast director (shot=%s).\n", resumedShot.c_str());
                return;
            }
            g_CineCam.directorRecoveryResumeAt = now + std::chrono::seconds(3);
        }

        SDK::UClass* marbleClass = SDK::AMarble::StaticClass();
        SDK::UClass* followCamClass = SDK::AFollowCamera::StaticClass();
        SDK::AActor* viewTarget = playerController->GetViewTarget();
        SDK::AMarble* prevFollowed = g_CineCam.followedMarble.GetIfValid();

        // 1. Handle lost / destroyed view target (e.g., player died and camera fell back to FollowCamera or null).
        if (!MemoryHelpers::IsValidLiveUObject(viewTarget) || !marbleClass || !viewTarget->IsA(marbleClass))
        {
            const bool bHadFollowedPlayer = !g_CineCam.followedMarbleName.empty();

            if (MemoryHelpers::IsValidLiveUObject(viewTarget) && followCamClass && viewTarget->IsA(followCamClass))
            {
                auto* followCam = static_cast<SDK::AFollowCamera*>(viewTarget);
                DisableCameraActorPhysicalCollision(followCam);
                if (MemoryHelpers::IsValidLiveUObject(followCam->CameraBoom))
                {
                    DisableSpringArmCollision(followCam->CameraBoom);
                    SDK::FRotator boomRot = followCam->CameraBoom->K2_GetComponentRotation();
                    boomRot.Pitch = -24.0;
                    boomRot.Roll = 0.0;
                    SDK::FHitResult hit{};
                    followCam->CameraBoom->K2_SetWorldRotation(boomRot, false, &hit, true);
                }
            }

            bool bPrevFinished = false;
            if (bHadFollowedPlayer)
            {
                bPrevFinished = WasMarbleLikelyFinished(
                    g_CineCam.followedMarbleName,
                    prevFollowed,
                    g_CineCam.followedMarbleLastTrackLeftM,
                    gameMode,
                    gameState,
                    finishLine);
                if (bPrevFinished)
                {
                    ResetConsecutiveDeathStreak();
                }
                else
                {
                    const int streak = RecordFocusedMarbleDeath(prevFollowed, g_CineCam.followedMarbleName);
                    if (streak >= kConsecutiveDeathsForceOutOfGroup)
                    {
                        if (ForceOutOfGroupDeathEscape(playerController, gameMode, gameState, finishLine, prevFollowed))
                            return;
                    }
                }
            }

            const bool bFinishSettleElapsed = bPrevFinished &&
                (g_CineCam.lastPlayerSwitchTime == std::chrono::steady_clock::time_point{} ||
                 (now - g_CineCam.lastPlayerSwitchTime) >= std::chrono::milliseconds(850));
            const bool bSwitchDelayElapsed = (GetRemainingPlayerSwitchDelayMs(now) == 0) || bFinishSettleElapsed;
            const bool bRetryReady = bSwitchDelayElapsed &&
                (bHadFollowedPlayer ||
                 g_CineCam.lastReacquireAttempt == std::chrono::steady_clock::time_point{} ||
                 (now - g_CineCam.lastReacquireAttempt) >= std::chrono::milliseconds(300));

            if (bRetryReady)
            {
                g_CineCam.lastReacquireAttempt = now;
                if (SDK::AMarble* randomAlive = PickRandomAliveMarbleInCurrentGroup(gameMode, gameState, finishLine, nullptr, true))
                {
                    g_CineCam.lastObservedFinishedCount = curFinishedCount;
                    SwitchToMarbleSmooth(
                        playerController,
                        randomAlive,
                        0.75f,
                        bPrevFinished ? "player finished" : (bHadFollowedPlayer ? "player died" : "acquire alive player"));
                    return;
                }

                // Clear tracked name once we've tried switching so we throttle retries cleanly if 0 alive players remain.
                if (bHadFollowedPlayer)
                {
                    g_CineCam.followedMarble.Reset();
                    g_CineCam.followedMarbleName.clear();
                    g_CineCam.followedMarbleLastTrackLeftM = -1.0f;
                }

                if (!FocusMarbleAtPositionSmooth(1, 0.85f))
                {
                    g_CineCam.reacquireFailures++;
                    if (g_CineCam.reacquireFailures == 4)
                    {
                        Logger::Printf("[Camera] Falling back to key '1' to acquire a marble (viewTarget=%s).\n",
                            MemoryHelpers::IsValidLiveUObject(viewTarget) ? viewTarget->GetName().c_str() : "<null>");
                        PressKey('1');
                    }
                }
            }
            g_CineCam.lastObservedFinishedCount = curFinishedCount;
            return;
        }

        auto* marble = static_cast<SDK::AMarble*>(viewTarget);
        const float curMarbleTrackLeftM = GetMarbleTrackDistanceLeftSafe(marble);
        const bool bCurMarbleImminentFinish = IsMarbleInImminentFinishZone(marble, curMarbleTrackLeftM);
        const bool bCurMarbleFinishedNow = IsMarbleFinished(marble, gameMode, gameState, finishLine);
        const bool bCurMarbleDeadNow = IsMarbleDeadOrInvalid(marble);

        // 2. If the previously followed player finished/died and the engine auto-switched view targets,
        //    NEVER blindly adopt a game-assigned dead/finished/imminent-finish marble (which traps the camera
        //    in a finish-line stutter loop!). Immediately escape to a runway-safe racer further back on the track.
        if (!g_CineCam.followedMarbleName.empty() && prevFollowed != marble)
        {
            const bool bPrevFinished = WasMarbleLikelyFinished(
                g_CineCam.followedMarbleName,
                prevFollowed,
                g_CineCam.followedMarbleLastTrackLeftM,
                gameMode,
                gameState,
                finishLine);
            const bool bPrevDied = !bPrevFinished && ((prevFollowed == nullptr) || IsMarbleDeadOrInvalid(prevFollowed));
            if (bPrevFinished)
            {
                ResetConsecutiveDeathStreak();
            }
            else if (bPrevDied)
            {
                const int streak = RecordFocusedMarbleDeath(prevFollowed, g_CineCam.followedMarbleName);
                if (streak >= kConsecutiveDeathsForceOutOfGroup)
                {
                    if (ForceOutOfGroupDeathEscape(playerController, gameMode, gameState, finishLine, prevFollowed))
                    {
                        g_CineCam.lastObservedFinishedCount = curFinishedCount;
                        return;
                    }
                }
            }

            const bool bAutoTargetUnusable = bCurMarbleDeadNow || bCurMarbleFinishedNow || bCurMarbleImminentFinish;
            if (bAutoTargetUnusable)
            {
                // Escape immediately to a marble that actually has safe runway before the finish line
                // instead of adopting the engine's 0m/imminent-finisher hijack and re-arming a 6s cooldown!
                SDK::AMarble* safeReplacement = PickRandomAliveMarbleInCurrentGroup(gameMode, gameState, finishLine, marble, true);
                if (MemoryHelpers::IsValidLiveUObject(safeReplacement) &&
                    safeReplacement != marble &&
                    HasSafeFinishRunway(safeReplacement, -1.0f, kRelaxedFinishRunwayMeters, kRelaxedFinishEtaSeconds))
                {
                    g_CineCam.lastObservedFinishedCount = curFinishedCount;
                    SwitchToMarbleSmooth(
                        playerController,
                        safeReplacement,
                        0.85f,
                        bPrevFinished ? "escaped finish-line loop" : "player died");
                    return;
                }
            }
            else if (bPrevDied && GetRemainingPlayerSwitchDelayMs(now) == 0)
            {
                if (SDK::AMarble* randomAlive = PickRandomAliveMarbleInCurrentGroup(gameMode, gameState, finishLine, prevFollowed, true))
                {
                    g_CineCam.lastObservedFinishedCount = curFinishedCount;
                    SwitchToMarbleSmooth(playerController, randomAlive, 0.75f, "player died");
                    return;
                }
            }
        }

        // 3. If the currently followed player died / was eliminated, switch to a runway-safe random alive player
        //    in the current placement group (or force out-of-group after 5 consecutive deaths).
        if (bCurMarbleDeadNow)
        {
            const std::string curName = ExtractMarbleNameUtf8(marble);
            const bool bCurFinished = WasMarbleLikelyFinished(
                curName,
                marble,
                (prevFollowed == marble) ? g_CineCam.followedMarbleLastTrackLeftM : curMarbleTrackLeftM,
                gameMode,
                gameState,
                finishLine);
            if (bCurFinished)
            {
                ResetConsecutiveDeathStreak();
            }
            else
            {
                const int streak = RecordFocusedMarbleDeath(marble, curName);
                if (streak >= kConsecutiveDeathsForceOutOfGroup)
                {
                    if (ForceOutOfGroupDeathEscape(playerController, gameMode, gameState, finishLine, marble))
                    {
                        g_CineCam.lastObservedFinishedCount = curFinishedCount;
                        return;
                    }
                }
            }

            const bool bCanSwitchNow = (GetRemainingPlayerSwitchDelayMs(now) == 0) ||
                (bCurFinished && (g_CineCam.lastPlayerSwitchTime == std::chrono::steady_clock::time_point{} ||
                                  (now - g_CineCam.lastPlayerSwitchTime) >= std::chrono::milliseconds(900)));
            if (bCanSwitchNow)
            {
                if (SDK::AMarble* randomAlive = PickRandomAliveMarbleInCurrentGroup(gameMode, gameState, finishLine, marble, true))
                {
                    if (HasSafeFinishRunway(randomAlive, -1.0f, kRelaxedFinishRunwayMeters, kRelaxedFinishEtaSeconds) ||
                        GetRemainingPlayerSwitchDelayMs(now) == 0)
                    {
                        g_CineCam.lastObservedFinishedCount = curFinishedCount;
                        SwitchToMarbleSmooth(playerController, randomAlive, 0.75f, bCurFinished ? "player finished" : "player died");
                        return;
                    }
                }
            }
        }

        // 4. If the currently followed player has finished the race, reset the death streak and switch to a
        //    runway-safe alive (unfinished) player so we don't chain-switch across consecutive finishers.
        if (bCurMarbleFinishedNow)
        {
            ResetConsecutiveDeathStreak();
            const bool bFinishSettleElapsed =
                (g_CineCam.lastPlayerSwitchTime == std::chrono::steady_clock::time_point{} ||
                 (now - g_CineCam.lastPlayerSwitchTime) >= std::chrono::milliseconds(900));
            if (bFinishSettleElapsed)
            {
                if (SDK::AMarble* randomAlive = PickRandomAliveMarbleInCurrentGroup(gameMode, gameState, finishLine, marble, true))
                {
                    // Only switch away from a finisher if the next marble actually has safe runway (or cooldown elapsed);
                    // if literally all remaining marbles are at 0-60m, avoid stuttering across the final finishers.
                    if (HasSafeFinishRunway(randomAlive, -1.0f, kRelaxedFinishRunwayMeters, kRelaxedFinishEtaSeconds) ||
                        GetRemainingPlayerSwitchDelayMs(now) == 0)
                    {
                        g_CineCam.lastObservedFinishedCount = curFinishedCount;
                        SwitchToMarbleSmooth(playerController, randomAlive, 0.85f, "player finished");
                        return;
                    }
                }
            }
        }

        if (prevFollowed != marble)
        {
            const std::string prevName = g_CineCam.followedMarbleName;
            const std::string newName = ExtractMarbleNameUtf8(marble);
            SwitchCooldownInfo switchInfo{};
            const bool bHasSwitchInfo = !bCurMarbleDeadNow && !bCurMarbleFinishedNow && !bCurMarbleImminentFinish;
            if (bHasSwitchInfo)
            {
                RecordPlayerSwitchAndApplyCooldown(prevFollowed, prevName, marble, newName, now, 650, &switchInfo);
            }
            else
            {
                SyncPlacementGroupToMarble(marble, newName);
            }
            g_CineCam.followedMarble.Store(marble);
            g_CineCam.followedMarbleName = newName;
            g_CineCam.followedMarbleLastTrackLeftM = curMarbleTrackLeftM;
            g_CineCam.bSuppressPlayerCard = false;
            g_CineCam.bDirectorRecoveryToChase = false;
            g_CineCam.bOcclusionOverrideActive = false;
            g_CineCam.occlusionDistanceScale = 1.0f;
            g_CineCam.lastOcclusionCheckTime = {};
            g_CineCam.chaseBlockedSince = {};
            g_CineCam.chaseClearSince = {};
            g_CineCam.cameraCollisionSince = {};
            g_CineCam.cameraCollisionClearSince = {};
            g_CineCam.collisionRecoveryStreak = 0;
            g_CineCam.currentBoomLagSpeed = 6.5f;
            g_CineCam.currentBoomRotLagSpeed = 5.0f;
            SeedChaseFromMarbleOrController(playerController, marble);
            LogCameraPlayerSwitch(
                newName.empty() ? marble->GetName() : newName,
                marble,
                "chase target",
                false,
                bHasSwitchInfo ? &switchInfo : nullptr);
        }
        else
        {
            if (curMarbleTrackLeftM >= 0.0f)
            {
                g_CineCam.followedMarbleLastTrackLeftM = curMarbleTrackLeftM;
            }
            SyncPlacementGroupToMarble(marble, g_CineCam.followedMarbleName);
            const std::string curDisplayName = g_CineCam.followedMarbleName.empty()
                ? marble->GetName()
                : g_CineCam.followedMarbleName;
            if (!curDisplayName.empty() && !EqualsIgnoreCase(g_CineCam.lastLoggedViewedPlayer, curDisplayName))
            {
                LogCameraPlayerSwitch(curDisplayName, marble, "chase target", false, nullptr);
            }
        }
        g_CineCam.lastObservedFinishedCount = curFinishedCount;

        // 5. Smart weighted proactive switching in Chase mode (respects dwell, hysteresis, priority tiers & cooldowns).
        if (IsSmartCameraSwitchingEnabled() &&
            !bCurMarbleDeadNow &&
            !bCurMarbleFinishedNow &&
            (g_CineCam.lastSmartEvalTime == std::chrono::steady_clock::time_point{} ||
             (now - g_CineCam.lastSmartEvalTime) >= std::chrono::milliseconds(250)))
        {
            g_CineCam.lastSmartEvalTime = now;
            const InternalPlacementSnapshot& smartSnap = GetInternalPlacementList();
            if (smartSnap.bValid)
            {
                const SmartSelectorContext smartCtx = BuildSmartSelectorContext(
                    smartSnap, gameMode, gameState, finishLine, marble, now);
                const SmartSwitchDecision smartDec = EvaluateSmartProactiveSwitch(smartCtx);
                if (smartDec.bShouldSwitch &&
                    MemoryHelpers::IsValidLiveUObject(smartDec.Pick.Marble) &&
                    smartDec.Pick.Marble != marble)
                {
                    g_CineCam.lastSmartPickSummary = smartDec.Pick.ReasonSummary;
                    SwitchToMarbleSmooth(
                        playerController,
                        smartDec.Pick.Marble,
                        0.85f,
                        smartDec.ReasonTag.c_str(),
                        true);
                    return;
                }
            }
        }

        if (g_CineCam.bSuppressPlayerCard && IsPlayerCardCurrentlyVisible(GetActiveMarbleHUD()))
        {
            HideRacePlayerCard();
        }

        const bool bInBlendWindow = (now < g_CineCam.blendFinishTime);
        if (bInBlendWindow)
        {
            SDK::AMarble* outgoingMarble = g_CineCam.blendingFromMarble.GetIfValid();
            if (MemoryHelpers::IsValidLiveUObject(outgoingMarble) && outgoingMarble != marble)
            {
                StabilizeMarbleCameraBoom(outgoingMarble, g_CineCam.currentYaw, g_CineCam.currentPitch, false, true);
            }
        }
        else if (g_CineCam.blendingFromMarble.GetIfValid() != nullptr)
        {
            g_CineCam.blendingFromMarble.Reset();
        }

        ApplyCinematicBoom(marble, !bInBlendWindow);

        const SDK::FVector vel = GetMarbleVelocityRobust(marble, dt);
        const double horizSpeed = std::sqrt(vel.X * vel.X + vel.Y * vel.Y);
        const double totalSpeed = std::sqrt(vel.X * vel.X + vel.Y * vel.Y + vel.Z * vel.Z);

        float chaseYaw = g_CineCam.currentYaw;
        float chasePitch = -24.0f;
        float chaseYawRate = 2.8f;
        float chasePitchRate = 3.2f;

        if (horizSpeed > 60.0)
        {
            constexpr double kRadToDeg = 57.29577951308232;
            const double moveYawDeg = std::atan2(vel.Y, vel.X) * kRadToDeg;
            const double swayDeg = std::sin(static_cast<double>(g_CineCam.elapsedSec) * 0.40) * 14.0;
            chaseYaw = static_cast<float>(NormalizeAngleDeg(moveYawDeg + swayDeg));

            // Bias downward pitch slightly steeper during fast vertical drops so we stay ahead of ledges.
            const double dropExtraPitch = (vel.Z < -300.0) ? std::clamp((vel.Z + 300.0) / 80.0, -18.0, 0.0) : 0.0;
            const double slopePitch = std::clamp(-24.0 + (vel.Z / 160.0) + dropExtraPitch, -52.0, -14.0);
            chasePitch = static_cast<float>(slopePitch);
            chaseYawRate = (horizSpeed > 300.0) ? 3.2f : 2.2f;
        }
        else
        {
            chaseYaw = static_cast<float>(NormalizeAngleDeg(static_cast<double>(g_CineCam.currentYaw) + static_cast<double>(dt) * 18.0));
            chasePitch = (vel.Z < -350.0) ? -42.0f : -22.0f;
            chaseYawRate = 4.5f;
            chasePitchRate = 2.5f;
        }

        float baseTargetDistance = customDistance;
        if (!bUseCustomDistance)
        {
            const float speedNorm = static_cast<float>(std::clamp(totalSpeed / 2200.0, 0.0, 1.0));
            baseTargetDistance = kDefaultChaseMinDistance + speedNorm * kDefaultChaseSpeedBonus;
        }

        // 5. Occlusion detection & automatic unblocked angle recovery (especially on sudden height drops).
        if (g_CineCam.lastOcclusionCheckTime == std::chrono::steady_clock::time_point{} ||
            (now - g_CineCam.lastOcclusionCheckTime) >= std::chrono::milliseconds(50))
        {
            g_CineCam.lastOcclusionCheckTime = now;

            const SDK::FVector marbleLoc = GetMarbleWorldLocationSafe(marble);
            SDK::FVector pivot{ marbleLoc.X, marbleLoc.Y, marbleLoc.Z + kCameraTargetOffsetZ };
            if (MemoryHelpers::IsValidLiveUObject(marble->_CameraBoom))
            {
                const SDK::FVector boomLoc = marble->_CameraBoom->K2_GetComponentLocation();
                if (std::isfinite(boomLoc.X) && std::isfinite(boomLoc.Y) && std::isfinite(boomLoc.Z))
                {
                    pivot = SDK::FVector{
                        boomLoc.X + marble->_CameraBoom->TargetOffset.X,
                        boomLoc.Y + marble->_CameraBoom->TargetOffset.Y,
                        boomLoc.Z + marble->_CameraBoom->TargetOffset.Z
                    };
                }
            }

            bool bLiveCamBlocked = false;
            bool bLiveCamColliding = false;
            std::string chaseColHitName;
            if (now >= g_CineCam.blendFinishTime)
            {
                SDK::FVector liveCamLoc{};
                bool bHasLiveCamLoc = false;
                if (MemoryHelpers::IsValidLiveUObject(playerController->PlayerCameraManager))
                {
                    liveCamLoc = playerController->PlayerCameraManager->GetCameraLocation();
                    bHasLiveCamLoc = std::isfinite(liveCamLoc.X) && std::isfinite(liveCamLoc.Y) && std::isfinite(liveCamLoc.Z);
                }
                else if (MemoryHelpers::IsValidLiveUObject(marble->CameraComponent))
                {
                    liveCamLoc = marble->CameraComponent->K2_GetComponentLocation();
                    bHasLiveCamLoc = std::isfinite(liveCamLoc.X) && std::isfinite(liveCamLoc.Y) && std::isfinite(liveCamLoc.Z);
                }

                if (bHasLiveCamLoc)
                {
                    bLiveCamBlocked = !ProbeCameraSightline(marble, marbleLoc, liveCamLoc, nullptr);
                    bLiveCamColliding = ProbeCameraBodyCollision(marble, liveCamLoc, marbleLoc, &chaseColHitName, nullptr);
                }
            }

            // Sustained camera collision detection (> CameraCollisionRecoveryMs) for chase mode.
            if (bLiveCamColliding)
            {
                g_CineCam.cameraCollisionClearSince = {};
                if (!chaseColHitName.empty())
                    g_CineCam.lastCollisionHitName = chaseColHitName;
                if (g_CineCam.cameraCollisionSince == std::chrono::steady_clock::time_point{})
                {
                    g_CineCam.cameraCollisionSince = now;
                }
                const auto collidingMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                    now - g_CineCam.cameraCollisionSince).count();
                const bool bCooldownReady =
                    (g_CineCam.lastCollisionRecoveryTime == std::chrono::steady_clock::time_point{}) ||
                    ((now - g_CineCam.lastCollisionRecoveryTime) >= std::chrono::milliseconds(1000));

                if (collidingMs >= GetCameraCollisionRecoveryMs() && bCooldownReady)
                {
                    g_CineCam.lastCollisionRecoveryTime = now;
                    g_CineCam.cameraCollisionSince = {};
                    float newYaw = g_CineCam.currentYaw;
                    float newPitch = g_CineCam.currentPitch;
                    float newScale = 1.0f;
                    FindBestUnblockedCameraAngle(
                        marble,
                        marbleLoc,
                        pivot,
                        baseTargetDistance,
                        chaseYaw,
                        chasePitch,
                        g_CineCam.currentYaw,
                        g_CineCam.currentPitch,
                        kCameraSocketOffsetZ,
                        newYaw,
                        newPitch,
                        newScale);

                    g_CineCam.bOcclusionOverrideActive = true;
                    g_CineCam.occlusionTargetYaw = newYaw;
                    g_CineCam.occlusionTargetPitch = newPitch;
                    g_CineCam.occlusionDistanceScale = newScale;
                    g_CineCam.occlusionHoldUntil = now + std::chrono::milliseconds(1500);

                    const char* hitLabel = g_CineCam.lastCollisionHitName.empty()
                        ? "map_piece"
                        : g_CineCam.lastCollisionHitName.c_str();
                    Logger::Printf("[Camera] Chase camera collision with map piece detected for %lldms (hit=%s, marble=%s); recovering to yaw=%.1f pitch=%.1f distScale=%.2f\n",
                        static_cast<long long>(collidingMs),
                        hitLabel,
                        g_CineCam.followedMarbleName.empty() ? marble->GetName().c_str() : g_CineCam.followedMarbleName.c_str(),
                        newYaw,
                        newPitch,
                        newScale);
                }
            }
            else if (g_CineCam.cameraCollisionSince != std::chrono::steady_clock::time_point{})
            {
                if (g_CineCam.cameraCollisionClearSince == std::chrono::steady_clock::time_point{})
                {
                    g_CineCam.cameraCollisionClearSince = now;
                }
                else if ((now - g_CineCam.cameraCollisionClearSince) >= std::chrono::milliseconds(kCameraCollisionClearGraceMs))
                {
                    g_CineCam.cameraCollisionSince = {};
                    g_CineCam.cameraCollisionClearSince = {};
                    g_CineCam.lastCollisionHitName.clear();
                }
            }

            if (g_CineCam.bOcclusionOverrideActive)
            {
                const float overrideArm = (std::max)(220.0f, baseTargetDistance * g_CineCam.occlusionDistanceScale);
                const SDK::FVector overrideCamPos = ComputeSpringArmCameraPos(
                    pivot,
                    g_CineCam.occlusionTargetPitch,
                    g_CineCam.occlusionTargetYaw,
                    overrideArm,
                    kCameraSocketOffsetZ);
                const bool bOverrideClear = ProbeCameraSightline(marble, marbleLoc, overrideCamPos, nullptr);

                if (!bOverrideClear)
                {
                    g_CineCam.chaseClearSince = {};
                    if (g_CineCam.chaseBlockedSince == std::chrono::steady_clock::time_point{})
                    {
                        g_CineCam.chaseBlockedSince = now;
                    }
                    if ((now - g_CineCam.chaseBlockedSince) >= std::chrono::milliseconds(160))
                    {
                        g_CineCam.chaseBlockedSince = now;
                        float newYaw = g_CineCam.occlusionTargetYaw;
                        float newPitch = g_CineCam.occlusionTargetPitch;
                        float newScale = g_CineCam.occlusionDistanceScale;
                        FindBestUnblockedCameraAngle(
                            marble,
                            marbleLoc,
                            pivot,
                            baseTargetDistance,
                            chaseYaw,
                            chasePitch,
                            g_CineCam.currentYaw,
                            g_CineCam.currentPitch,
                            kCameraSocketOffsetZ,
                            newYaw,
                            newPitch,
                            newScale);
                        g_CineCam.occlusionTargetYaw = newYaw;
                        g_CineCam.occlusionTargetPitch = newPitch;
                        g_CineCam.occlusionDistanceScale = newScale;
                        g_CineCam.occlusionHoldUntil = now + std::chrono::milliseconds(1300);
                    }
                }
                else
                {
                    g_CineCam.chaseBlockedSince = {};
                    if (!bLiveCamBlocked && now >= g_CineCam.occlusionHoldUntil)
                    {
                        const SDK::FVector chaseCamPos = ComputeSpringArmCameraPos(
                            pivot,
                            chasePitch,
                            chaseYaw,
                            baseTargetDistance,
                            kCameraSocketOffsetZ);
                        if (ProbeCameraSightline(marble, marbleLoc, chaseCamPos, nullptr))
                        {
                            if (g_CineCam.chaseClearSince == std::chrono::steady_clock::time_point{})
                            {
                                g_CineCam.chaseClearSince = now;
                            }
                            if ((now - g_CineCam.chaseClearSince) >= std::chrono::milliseconds(350))
                            {
                                g_CineCam.bOcclusionOverrideActive = false;
                                g_CineCam.occlusionDistanceScale = 1.0f;
                                g_CineCam.chaseClearSince = {};
                            }
                        }
                        else
                        {
                            g_CineCam.chaseClearSince = {};
                            // Normal chase angle is still obstructed; hold our clear override angle.
                            g_CineCam.occlusionHoldUntil = now + std::chrono::milliseconds(500);
                        }
                    }
                    else
                    {
                        g_CineCam.chaseClearSince = {};
                    }
                }
            }
            else
            {
                const SDK::FVector desiredCamPos = ComputeSpringArmCameraPos(
                    pivot,
                    g_CineCam.currentPitch,
                    g_CineCam.currentYaw,
                    g_CineCam.currentDistance,
                    kCameraSocketOffsetZ);
                const bool bDesiredBlocked = !ProbeCameraSightline(marble, marbleLoc, desiredCamPos, nullptr);

                if (bLiveCamBlocked || bDesiredBlocked)
                {
                    if (g_CineCam.chaseBlockedSince == std::chrono::steady_clock::time_point{})
                    {
                        g_CineCam.chaseBlockedSince = now;
                    }
                    if ((now - g_CineCam.chaseBlockedSince) >= std::chrono::milliseconds(180))
                    {
                        g_CineCam.chaseBlockedSince = {};
                        g_CineCam.chaseClearSince = {};
                        float newYaw = g_CineCam.currentYaw;
                        float newPitch = g_CineCam.currentPitch;
                        float newScale = 1.0f;
                        const bool bFoundFullyClear = FindBestUnblockedCameraAngle(
                            marble,
                            marbleLoc,
                            pivot,
                            baseTargetDistance,
                            chaseYaw,
                            chasePitch,
                            g_CineCam.currentYaw,
                            g_CineCam.currentPitch,
                            kCameraSocketOffsetZ,
                            newYaw,
                            newPitch,
                            newScale);

                        g_CineCam.bOcclusionOverrideActive = true;
                        g_CineCam.occlusionTargetYaw = newYaw;
                        g_CineCam.occlusionTargetPitch = newPitch;
                        g_CineCam.occlusionDistanceScale = newScale;
                        g_CineCam.occlusionHoldUntil = now + std::chrono::milliseconds(1300);

                        if (g_CineCam.lastOcclusionLogTime == std::chrono::steady_clock::time_point{} ||
                            (now - g_CineCam.lastOcclusionLogTime) >= std::chrono::seconds(1))
                        {
                            g_CineCam.lastOcclusionLogTime = now;
                            Logger::Printf("[Camera] View blocked (marble=%s, velZ=%.0f); %s yaw=%.1f pitch=%.1f distScale=%.2f\n",
                                g_CineCam.followedMarbleName.empty() ? marble->GetName().c_str() : g_CineCam.followedMarbleName.c_str(),
                                vel.Z,
                                bFoundFullyClear ? "gliding to clear angle" : "easing in to best sightline",
                                newYaw,
                                newPitch,
                                newScale);
                        }
                    }
                }
                else
                {
                    g_CineCam.chaseBlockedSince = {};
                }
            }
        }

        // Smoothly adjust boom lag during vertical drops or occlusion recovery so motion stays fluid and non-snappy.
        if (MemoryHelpers::IsValidLiveUObject(marble->_CameraBoom))
        {
            float targetLagSpeed = 6.5f;
            float targetRotLagSpeed = 5.0f;
            if (vel.Z < -300.0)
            {
                const float dropFactor = static_cast<float>(std::clamp((-vel.Z - 300.0) / 900.0, 0.0, 1.0));
                targetLagSpeed = 6.5f + dropFactor * 6.5f;
                targetRotLagSpeed = 5.0f + dropFactor * 3.0f;
            }
            if (g_CineCam.bOcclusionOverrideActive)
            {
                targetLagSpeed = (std::max)(targetLagSpeed, 9.5f);
                targetRotLagSpeed = (std::max)(targetRotLagSpeed, 6.5f);
            }
            const float lagAlpha = 1.0f - std::exp(-3.5f * dt);
            g_CineCam.currentBoomLagSpeed += (targetLagSpeed - g_CineCam.currentBoomLagSpeed) * lagAlpha;
            g_CineCam.currentBoomRotLagSpeed += (targetRotLagSpeed - g_CineCam.currentBoomRotLagSpeed) * lagAlpha;
            marble->_CameraBoom->CameraLagSpeed = g_CineCam.currentBoomLagSpeed;
            marble->_CameraBoom->CameraRotationLagSpeed = g_CineCam.currentBoomRotLagSpeed;
        }

        const float targetYaw = g_CineCam.bOcclusionOverrideActive ? g_CineCam.occlusionTargetYaw : chaseYaw;
        const float targetPitch = g_CineCam.bOcclusionOverrideActive ? g_CineCam.occlusionTargetPitch : chasePitch;
        const float yawRate = g_CineCam.bOcclusionOverrideActive ? 3.6f : chaseYawRate;
        const float pitchRate = g_CineCam.bOcclusionOverrideActive ? 3.4f : chasePitchRate;

        const float yawAlpha = 1.0f - std::exp(-yawRate * dt);
        const float pitchAlpha = 1.0f - std::exp(-pitchRate * dt);
        const double rawYawDelta = NormalizeAngleDeg(static_cast<double>(targetYaw) - static_cast<double>(g_CineCam.currentYaw));
        const double maxYawStep = static_cast<double>((g_CineCam.bOcclusionOverrideActive ? 105.0f : 140.0f) * dt);
        const double yawStep = std::clamp(rawYawDelta * static_cast<double>(yawAlpha), -maxYawStep, maxYawStep);
        g_CineCam.currentYaw = static_cast<float>(NormalizeAngleDeg(static_cast<double>(g_CineCam.currentYaw) + yawStep));

        const float rawPitchDelta = targetPitch - g_CineCam.currentPitch;
        const float maxPitchStep = (g_CineCam.bOcclusionOverrideActive ? 65.0f : 90.0f) * dt;
        const float pitchStep = std::clamp(rawPitchDelta * pitchAlpha, -maxPitchStep, maxPitchStep);
        g_CineCam.currentPitch = std::clamp(g_CineCam.currentPitch + pitchStep, -85.0f, -10.0f);

        SDK::FRotator newRot;
        newRot.Pitch = static_cast<double>(g_CineCam.currentPitch);
        newRot.Yaw = static_cast<double>(g_CineCam.currentYaw);
        newRot.Roll = 0.0;

        // Rotate AMarble's spring arm directly in world space (AMarble is not possessed by PC, so PC->SetControlRotation alone does not rotate _CameraBoom).
        if (MemoryHelpers::IsValidLiveUObject(marble->_CameraBoom))
        {
            marble->_CameraBoom->bUsePawnControlRotation = 0;
            marble->_CameraBoom->bInheritPitch = 0;
            marble->_CameraBoom->bInheritYaw = 0;
            marble->_CameraBoom->bInheritRoll = 0;
            marble->_CameraBoom->bAbsoluteRotation = 1;
            SDK::FHitResult sweepHit{};
            marble->_CameraBoom->K2_SetWorldRotation(newRot, false, &sweepHit, true);
        }
        ZeroMarbleCameraComponentRoll(marble);
        marble->_SpringArmRotation = newRot;
        playerController->SetControlRotation(newRot);

        const float effectiveScale = g_CineCam.bOcclusionOverrideActive ? g_CineCam.occlusionDistanceScale : 1.0f;
        const float targetDistance = (std::max)(200.0f, baseTargetDistance * effectiveScale);
        const float distRate = g_CineCam.bOcclusionOverrideActive ? 2.6f : 2.4f;
        const float distAlpha = 1.0f - std::exp(-distRate * dt);
        g_CineCam.currentDistance += (targetDistance - g_CineCam.currentDistance) * distAlpha;
        SetFocusCameraDistance(g_CineCam.currentDistance);

        if (g_CineCam.lastDebugLogTime == std::chrono::steady_clock::time_point{} ||
            (now - g_CineCam.lastDebugLogTime) >= std::chrono::seconds(3))
        {
            g_CineCam.lastDebugLogTime = now;
            Logger::Printf("[Camera] Chase marble=%s speed=%.0f velZ=%.0f yaw=%.1f pitch=%.1f dist=%.0f occluded=%d\n",
                g_CineCam.followedMarbleName.empty() ? ExtractMarbleNameUtf8(marble).c_str() : g_CineCam.followedMarbleName.c_str(),
                totalSpeed,
                vel.Z,
                g_CineCam.currentYaw,
                g_CineCam.currentPitch,
                g_CineCam.currentDistance,
                g_CineCam.bOcclusionOverrideActive ? 1 : 0);
        }
    }

    std::string GetSpectatedPlayerName()
    {
        SDK::APlayerController* PC = GetLocalPlayerController();
        if (!PC)
            return "";

        // Ask the Engine which Actor the camera is currently attached to!
        SDK::AActor* ViewTarget = PC->GetViewTarget();
        if (MemoryHelpers::IsValidLiveUObject(ViewTarget) &&
            ViewTarget->IsA(SDK::AMarble::StaticClass()))
        {
            return ExtractMarbleNameUtf8(static_cast<SDK::AMarble*>(ViewTarget));
        }

        return "";
    }

    std::string GetPositionFocusSummary(int position)
    {
        if (position < 1)
            position = 1;

        const char* ordinal = "1st";
        if (position == 2) ordinal = "2nd";
        else if (position == 3) ordinal = "3rd";

        SDK::AMarbleRaceGameMode* GameMode = GetMarbleGameMode();
        SDK::AMarbleRaceGameState* GameState = GetActiveRaceGameState(GameMode);
        SDK::AFinishLine* FinishActor = GetFinishLineActor(GameMode, GameState);
        SDK::FVector finishPos{};
        const bool bHasFinishPos = MemoryHelpers::IsValidLiveUObject(FinishActor);
        if (bHasFinishPos)
        {
            finishPos = FinishActor->K2_GetActorLocation();
        }

        std::string playerName;
        SDK::AMarble* targetMarble = FindMarbleAtInternalPlacement(position);
        if (MemoryHelpers::IsValidLiveUObject(targetMarble))
        {
            playerName = ExtractMarbleNameUtf8(targetMarble);
        }

        if (playerName.empty())
        {
            const InternalPlacementSnapshot& placementSnap = GetInternalPlacementList();
            if (placementSnap.bValid && static_cast<size_t>(position) <= placementSnap.Entries.size())
            {
                const TrackPlacementEntry& pe = placementSnap.Entries[static_cast<size_t>(position - 1)];
                if (!pe.Name.empty())
                    playerName = pe.Name;
                if (!targetMarble && MemoryHelpers::IsValidLiveUObject(pe.Marble))
                    targetMarble = pe.Marble;
            }
        }

        if (!targetMarble && GameMode && !playerName.empty())
        {
            targetMarble = FindMarbleByNameSafe(GameMode, playerName);
        }

        if (playerName.empty())
        {
            playerName = GetSpectatedPlayerName();
        }

        if (playerName.empty())
        {
            return std::string("Focused the camera on ") + ordinal + " place.";
        }

        LiveRacerInfo info{};
        SDK::FVector pos{};
        if (targetMarble)
        {
            PopulateRacerActorData(targetMarble, finishPos, bHasFinishPos, info, pos);
        }

        std::string summary = std::string("Now focusing ") + ordinal + " place: " + playerName;
        std::vector<std::string> details;
        if (info.bIsLapsMarble && info.Lap > 0)
        {
            if (GameMode && GameMode->IsA(SDK::AMarbleLapsRaceGameMode::StaticClass()))
            {
                const int reqLaps = static_cast<SDK::AMarbleLapsRaceGameMode*>(GameMode)->RequiredLaps;
                if (reqLaps > 0)
                    details.push_back("Lap " + std::to_string(info.Lap) + "/" + std::to_string(reqLaps));
                else
                    details.push_back("Lap " + std::to_string(info.Lap));
            }
            else
            {
                details.push_back("Lap " + std::to_string(info.Lap));
            }
        }
        if (info.SpeedMetersPerSec >= 0.0f)
        {
            char buf[32];
            snprintf(buf, sizeof(buf), "%.1f m/s", info.SpeedMetersPerSec);
            details.push_back(buf);
        }
        if (!info.bIsLapsMarble && info.DistanceToFinishMeters >= 0.0f)
        {
            char buf[32];
            snprintf(buf, sizeof(buf), "%.0fm to finish", info.DistanceToFinishMeters);
            details.push_back(buf);
        }

        if (!details.empty())
        {
            summary += " (";
            for (size_t i = 0; i < details.size(); ++i)
            {
                if (i > 0) summary += ", ";
                summary += details[i];
            }
            summary += ")";
        }
        summary += ".";
        return summary;
    }

}
