#include "Gamemodes/Race/RaceInternal.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cwchar>
#include <unordered_map>
#include <unordered_set>

namespace Mode_Race
{
    using namespace Internal;

    int GetRaceTotalPlayerCount()
    {
        SDK::AMarbleRaceGameMode* CurrentGameMode = GetMarbleGameMode();
        return CurrentGameMode ? CurrentGameMode->PlayersJoined : 0;
    }

    int GetRaceDeadPlayerCount()
    {
        SDK::AMarbleRaceGameMode* CurrentGameMode = GetMarbleGameMode();
        return CurrentGameMode ? CurrentGameMode->PlayersEliminated : 0;
    }

    int GetRaceFinishedPlayerCount()
    {
        SDK::AMarbleRaceGameMode* CurrentGameMode = GetMarbleGameMode();
        return CurrentGameMode ? CurrentGameMode->PlayersFinished : 0;
    }

    bool IsRaceWinnerWidgetVisible()
    {
        return FindVisibleRaceWinnerWidget() != nullptr;
    }

    bool IsRaceResultsWidgetVisible()
    {
        SDK::AMarbleRaceHUDY2* HUD = GetActiveMarbleHUD();
        if (MemoryHelpers::IsValidLiveUObject(HUD) &&
            MemoryHelpers::IsValidLiveUObject(HUD->MarbleRaceWidget) &&
            IsWidgetEffectivelyVisible(HUD->MarbleRaceWidget->RaceResultsWidget))
        {
            return true;
        }

        SDK::URaceResultsWidgetY2* resultsWidget = GetActiveRaceResultsWidget();
        return IsWidgetEffectivelyVisible(resultsWidget);
    }

    namespace
    {
        struct CachedPodiumEntry
        {
            int Rank = 0;
            std::string Name;
            std::string TimeText;
        };

        std::vector<CachedPodiumEntry> g_CachedWinnerPodium;

        struct RouteSamplePoint
        {
            SDK::FVector Pos{ 0.0, 0.0, 0.0 };
            float CumDistCm = 0.0f;
        };

        struct MarbleProgressHint
        {
            SDK::AMarble* MarblePtr = nullptr;
            float LastDistCm = 0.0f;
            std::chrono::steady_clock::time_point LastUpdated{};
        };

        struct TrackRouteCache
        {
            bool bInitialized = false;
            ETrackRouteSource Source = ETrackRouteSource::None;
            bool bIsClosedLoop = false;
            float TotalLengthCm = 0.0f;
            float FinishDistCm = 0.0f;
            std::vector<RouteSamplePoint> Points;
            std::chrono::steady_clock::time_point BuiltAt{};
            std::chrono::steady_clock::time_point LastBuildAttempt{};
            CachedUObject<SDK::AMarbleRaceGameMode> BuiltForGameMode;
            std::unordered_map<int32_t, MarbleProgressHint> MarbleHints;
            InternalPlacementSnapshot LastPlacement;
            std::chrono::steady_clock::time_point LastPlacementUpdate{};
        };

        TrackRouteCache g_TrackRoute;

        double DistSq3D(const SDK::FVector& a, const SDK::FVector& b)
        {
            const double dx = a.X - b.X;
            const double dy = a.Y - b.Y;
            const double dz = a.Z - b.Z;
            return dx * dx + dy * dy + dz * dz;
        }

        bool IsFiniteVec(const SDK::FVector& v)
        {
            return std::isfinite(v.X) && std::isfinite(v.Y) && std::isfinite(v.Z);
        }

        SDK::FVector GetMarblePosFast(SDK::AMarble* marble)
        {
            if (MemoryHelpers::IsValidLiveUObject(marble->PrimitiveRootComponent))
                return marble->PrimitiveRootComponent->K2_GetComponentLocation();
            if (MemoryHelpers::IsValidLiveUObject(marble->_MarbleMesh))
                return marble->_MarbleMesh->K2_GetComponentLocation();
            return marble->K2_GetActorLocation();
        }

        bool IsMarbleInactiveOrGhost(SDK::AMarble* marble)
        {
            SDK::UClass* marbleClass = SDK::AMarble::StaticClass();
            if (!MemoryHelpers::IsValidLiveUObject(marble) || !marbleClass || !marble->IsA(marbleClass))
                return true;

            SDK::UClass* ghostClass = SDK::AGhostMarble::StaticClass();
            if (ghostClass && marble->IsA(ghostClass))
                return true;

            if (marble->IsActorBeingDestroyed() || marble->bHidden != 0)
                return true;

            if (marble->MaxHealth > 0 && marble->CurrentHealth <= 0)
                return true;

            if (MemoryHelpers::IsValidLiveUObject(marble->PlayerState))
            {
                SDK::APawn* psPawn = marble->PlayerState->PawnPrivate;
                if (MemoryHelpers::IsValidLiveUObject(psPawn) && psPawn != static_cast<SDK::APawn*>(marble))
                    return true;
            }
            return false;
        }

        bool ProjectPointOntoPolyline(
            const std::vector<RouteSamplePoint>& pts,
            const SDK::FVector& worldPos,
            bool bRestrictWindow,
            float minDistCm,
            float maxDistCm,
            float& outAlongDistCm,
            double& outPerpDistSq)
        {
            if (pts.size() < 2 || !IsFiniteVec(worldPos))
                return false;

            bool bFound = false;
            double bestDistSq = 1e30;
            float bestAlong = 0.0f;

            for (size_t i = 0; i + 1 < pts.size(); ++i)
            {
                const float segStart = pts[i].CumDistCm;
                const float segEnd = pts[i + 1].CumDistCm;
                if (bRestrictWindow && (segEnd < minDistCm || segStart > maxDistCm))
                    continue;

                const SDK::FVector& a = pts[i].Pos;
                const SDK::FVector& b = pts[i + 1].Pos;
                const double abX = b.X - a.X;
                const double abY = b.Y - a.Y;
                const double abZ = b.Z - a.Z;
                const double abLenSq = abX * abX + abY * abY + abZ * abZ;

                double t = 0.0;
                if (abLenSq > 1e-4)
                {
                    const double apX = worldPos.X - a.X;
                    const double apY = worldPos.Y - a.Y;
                    const double apZ = worldPos.Z - a.Z;
                    t = std::clamp((apX * abX + apY * abY + apZ * abZ) / abLenSq, 0.0, 1.0);
                }

                const SDK::FVector proj{
                    a.X + abX * t,
                    a.Y + abY * t,
                    a.Z + abZ * t
                };
                const double dSq = DistSq3D(worldPos, proj);
                if (dSq < bestDistSq)
                {
                    bestDistSq = dSq;
                    bestAlong = segStart + static_cast<float>(t) * (segEnd - segStart);
                    bFound = true;
                }
            }

            if (bFound)
            {
                outAlongDistCm = bestAlong;
                outPerpDistSq = bestDistSq;
            }
            return bFound;
        }

        void FinalizeRoutePolyline(
            std::vector<SDK::FVector>& rawPoints,
            ETrackRouteSource source,
            bool bIsClosedLoop,
            const SDK::FVector& startPos,
            bool bHasStartPos,
            const SDK::FVector& finishPos,
            bool bHasFinishPos)
        {
            if (rawPoints.size() < 2)
                return;

            // 1. Deduplicate near-identical consecutive points & drop non-finite coordinates.
            std::vector<SDK::FVector> cleaned;
            cleaned.reserve(rawPoints.size());
            for (const auto& p : rawPoints)
            {
                if (!IsFiniteVec(p))
                    continue;
                if (!cleaned.empty() && DistSq3D(cleaned.back(), p) < 25.0)
                    continue;
                cleaned.push_back(p);
            }
            if (cleaned.size() < 2)
                return;

            // 2. Ensure polyline is oriented Start -> Finish (not Finish -> Start) for non-loop routes.
            if (!bIsClosedLoop && bHasFinishPos)
            {
                const double frontToFinish = DistSq3D(cleaned.front(), finishPos);
                const double backToFinish = DistSq3D(cleaned.back(), finishPos);
                bool bShouldReverse = (frontToFinish < backToFinish);
                if (bHasStartPos)
                {
                    const double forwardScore = DistSq3D(cleaned.front(), startPos) + backToFinish;
                    const double reverseScore = DistSq3D(cleaned.back(), startPos) + frontToFinish;
                    bShouldReverse = (reverseScore < forwardScore);
                }
                if (bShouldReverse)
                {
                    std::reverse(cleaned.begin(), cleaned.end());
                }
            }

            // 3. Subdivide long segments (> 300cm) so windowed projection stays smooth around curves & drops.
            std::vector<RouteSamplePoint> samples;
            samples.reserve(cleaned.size() * 2);
            float cumDist = 0.0f;
            samples.push_back(RouteSamplePoint{ cleaned[0], 0.0f });
            for (size_t i = 1; i < cleaned.size(); ++i)
            {
                const SDK::FVector& prev = cleaned[i - 1];
                const SDK::FVector& curr = cleaned[i];
                const double segLen = std::sqrt(DistSq3D(prev, curr));
                if (!std::isfinite(segLen) || segLen < 1.0)
                    continue;

                const int subSteps = std::clamp(static_cast<int>(std::ceil(segLen / 300.0)), 1, 16);
                for (int s = 1; s <= subSteps; ++s)
                {
                    const double frac = static_cast<double>(s) / static_cast<double>(subSteps);
                    const SDK::FVector pt{
                        prev.X + (curr.X - prev.X) * frac,
                        prev.Y + (curr.Y - prev.Y) * frac,
                        prev.Z + (curr.Z - prev.Z) * frac
                    };
                    const double stepLen = std::sqrt(DistSq3D(samples.back().Pos, pt));
                    cumDist += static_cast<float>(stepLen);
                    samples.push_back(RouteSamplePoint{ pt, cumDist });
                }
            }

            if (samples.size() < 2 || cumDist < 50.0f)
                return;

            float finishDistCm = cumDist;
            if (!bIsClosedLoop && bHasFinishPos)
            {
                float projFinish = cumDist;
                double perpSq = 1e30;
                if (ProjectPointOntoPolyline(samples, finishPos, false, 0.0f, cumDist, projFinish, perpSq) &&
                    projFinish >= cumDist * 0.55f &&
                    perpSq <= (2500.0 * 2500.0))
                {
                    finishDistCm = projFinish;
                }
            }

            g_TrackRoute.Points = std::move(samples);
            g_TrackRoute.Source = source;
            g_TrackRoute.bIsClosedLoop = bIsClosedLoop;
            g_TrackRoute.TotalLengthCm = cumDist;
            g_TrackRoute.FinishDistCm = (finishDistCm > 50.0f) ? finishDistCm : cumDist;
            g_TrackRoute.bInitialized = true;
            g_TrackRoute.BuiltAt = std::chrono::steady_clock::now();
        }

        bool TryBuildFromRouteProvider(
            SDK::AMarbleRaceGameState* gameState,
            bool bIsLapsMode,
            const SDK::FVector& startPos,
            bool bHasStartPos,
            const SDK::FVector& finishPos,
            bool bHasFinishPos)
        {
            SDK::UObject* providerObj = nullptr;
            bool bUseLapsGameStateDirect = false;

            if (MemoryHelpers::IsValidLiveUObject(gameState) &&
                gameState->IsA(SDK::ALapsGameState::StaticClass()))
            {
                providerObj = gameState;
                bUseLapsGameStateDirect = true;
            }
            else
            {
                SDK::APlayerController* pc = GetLocalPlayerController();
                SDK::UClass* mosPcClass = SDK::AMOSPlayerController::StaticClass();
                if (MemoryHelpers::IsValidLiveUObject(pc) && mosPcClass && pc->IsA(mosPcClass))
                {
                    auto* mosPc = static_cast<SDK::AMOSPlayerController*>(pc);
                    if (MemoryHelpers::IsValidLiveUObject(mosPc->ProceduralRaceCameraDirector))
                    {
                        SDK::UObject* rpObj = mosPc->ProceduralRaceCameraDirector->RouteProvider.GetObjectRef();
                        if (MemoryHelpers::IsValidLiveUObject(rpObj) &&
                            rpObj->Class &&
                            rpObj->Class->GetFunction("RaceAutoCameraRouteProvider", "GetRouteLength") != nullptr &&
                            rpObj->Class->GetFunction("RaceAutoCameraRouteProvider", "SampleRouteAtDistance") != nullptr)
                        {
                            providerObj = rpObj;
                        }
                    }
                }
            }

            if (!providerObj)
                return false;

            float routeLen = 0.0f;
            if (bUseLapsGameStateDirect)
            {
                routeLen = static_cast<SDK::ALapsGameState*>(providerObj)->GetRouteLength();
            }
            else
            {
                // Dumper-7 interface wrappers invoke AsUObject()->ProcessEvent, so the UObject* is the expected `this`.
                routeLen = reinterpret_cast<SDK::IRaceAutoCameraRouteProvider*>(providerObj)->GetRouteLength();
            }

            if (!std::isfinite(routeLen) || routeLen < 150.0f || routeLen > 5000000.0f)
                return false;

            const int numSamples = std::clamp(static_cast<int>(std::ceil(routeLen / 200.0f)), 24, 600);
            std::vector<SDK::FVector> rawPts;
            rawPts.reserve(static_cast<size_t>(numSamples) + 1);
            for (int i = 0; i <= numSamples; ++i)
            {
                const float dist = (routeLen * static_cast<float>(i)) / static_cast<float>(numSamples);
                SDK::FRaceAutoCameraRouteSample sample{};
                bool bOk = false;
                if (bUseLapsGameStateDirect)
                {
                    bOk = static_cast<SDK::ALapsGameState*>(providerObj)->SampleRouteAtDistance(dist, &sample);
                }
                else
                {
                    bOk = reinterpret_cast<SDK::IRaceAutoCameraRouteProvider*>(providerObj)->SampleRouteAtDistance(dist, &sample);
                }
                if (bOk && sample.bValid && IsFiniteVec(sample.Location))
                {
                    rawPts.push_back(sample.Location);
                }
            }

            if (rawPts.size() < 4)
                return false;

            FinalizeRoutePolyline(rawPts, ETrackRouteSource::RouteProvider, bIsLapsMode, startPos, bHasStartPos, finishPos, bHasFinishPos);
            return g_TrackRoute.bInitialized;
        }

        bool TryBuildFromSplineActor(
            SDK::AMarbleRaceGameState* gameState,
            bool bIsLapsMode,
            const SDK::FVector& startPos,
            bool bHasStartPos,
            const SDK::FVector& finishPos,
            bool bHasFinishPos)
        {
            SDK::USplineComponent* bestSpline = nullptr;
            float bestLen = 0.0f;

            auto considerSpline = [&](SDK::USplineComponent* spline)
            {
                if (!MemoryHelpers::IsValidLiveUObject(spline))
                    return;
                const float len = spline->GetSplineLength();
                if (std::isfinite(len) && len > 150.0f && len < 5000000.0f && len > bestLen)
                {
                    bestLen = len;
                    bestSpline = spline;
                }
            };

            // Prefer explicit RacePositionSplineActor on ALapsGameState first.
            if (MemoryHelpers::IsValidLiveUObject(gameState) &&
                gameState->IsA(SDK::ALapsGameState::StaticClass()))
            {
                auto* lapsGS = static_cast<SDK::ALapsGameState*>(gameState);
                if (MemoryHelpers::IsValidLiveUObject(lapsGS->RacePositionSplineActor))
                {
                    considerSpline(lapsGS->RacePositionSplineActor->SplineComponent);
                }
            }

            // Scan live ASplineActor instances in GObjects and pick the longest main track spline.
            if (!bestSpline && SDK::UObject::GObjects)
            {
                SDK::UClass* splineActorClass = SDK::ASplineActor::StaticClass();
                if (splineActorClass)
                {
                    const int objCount = SDK::UObject::GObjects->Num();
                    for (int i = objCount - 1; i >= 0; --i)
                    {
                        if (i >= SDK::UObject::GObjects->Num())
                            break;
                        SDK::UObject* obj = SDK::UObject::GObjects->GetByIndex(i);
                        if (!MemoryHelpers::IsValidLiveUObject(obj) || !obj->IsA(splineActorClass))
                            continue;
                        auto* actor = static_cast<SDK::ASplineActor*>(obj);
                        if (actor->IsActorBeingDestroyed())
                            continue;
                        considerSpline(actor->SplineComponent);
                    }
                }
            }

            if (!bestSpline || bestLen < 150.0f)
                return false;

            const int numSamples = std::clamp(static_cast<int>(std::ceil(bestLen / 200.0f)), 24, 600);
            std::vector<SDK::FVector> rawPts;
            rawPts.reserve(static_cast<size_t>(numSamples) + 1);
            for (int i = 0; i <= numSamples; ++i)
            {
                const float dist = (bestLen * static_cast<float>(i)) / static_cast<float>(numSamples);
                const SDK::FVector loc = bestSpline->GetLocationAtDistanceAlongSpline(dist, SDK::ESplineCoordinateSpace::World);
                if (IsFiniteVec(loc))
                {
                    rawPts.push_back(loc);
                }
            }

            if (rawPts.size() < 4)
                return false;

            FinalizeRoutePolyline(rawPts, ETrackRouteSource::SplineActor, bIsLapsMode, startPos, bHasStartPos, finishPos, bHasFinishPos);
            return g_TrackRoute.bInitialized;
        }

        bool TryBuildFromMapPieces(
            SDK::AMarbleRaceGameState* gameState,
            bool bIsLapsMode,
            const SDK::FVector& startPos,
            bool bHasStartPos,
            const SDK::FVector& finishPos,
            bool bHasFinishPos)
        {
            if (!SDK::UObject::GObjects)
                return false;

            SDK::UClass* pieceClass = SDK::AMapPiece::StaticClass();
            if (!pieceClass)
                return false;

            std::vector<SDK::AMapPiece*> pieces;
            const int objCount = SDK::UObject::GObjects->Num();
            for (int i = objCount - 1; i >= 0; --i)
            {
                if (i >= SDK::UObject::GObjects->Num())
                    break;
                SDK::UObject* obj = SDK::UObject::GObjects->GetByIndex(i);
                if (!MemoryHelpers::IsValidLiveUObject(obj) || !obj->IsA(pieceClass))
                    continue;
                auto* piece = static_cast<SDK::AMapPiece*>(obj);
                if (piece->IsActorBeingDestroyed())
                    continue;
                pieces.push_back(piece);
            }

            if (pieces.size() < 2)
                return false;

            // Find the terminal piece closest to FinishPiece / FinishLine.
            SDK::AMapPiece* endPiece = nullptr;
            if (MemoryHelpers::IsValidLiveUObject(gameState) &&
                MemoryHelpers::IsValidLiveUObject(gameState->FinishPiece) &&
                gameState->FinishPiece->IsA(pieceClass))
            {
                endPiece = static_cast<SDK::AMapPiece*>(gameState->FinishPiece);
            }
            if (!endPiece && bHasFinishPos)
            {
                double bestSq = 1e30;
                for (SDK::AMapPiece* p : pieces)
                {
                    const SDK::FVector loc = p->K2_GetActorLocation();
                    if (!IsFiniteVec(loc))
                        continue;
                    const double dSq = DistSq3D(loc, finishPos);
                    if (dSq < bestSq)
                    {
                        bestSq = dSq;
                        endPiece = p;
                    }
                }
            }

            // Walk _ParentMapPiece chain backward from Finish -> Start.
            std::vector<SDK::AMapPiece*> chain;
            if (endPiece)
            {
                std::unordered_set<SDK::AMapPiece*> visited;
                SDK::AMapPiece* cur = endPiece;
                while (MemoryHelpers::IsValidLiveUObject(cur) &&
                       cur->IsA(pieceClass) &&
                       visited.find(cur) == visited.end() &&
                       chain.size() < 512)
                {
                    visited.insert(cur);
                    chain.push_back(cur);
                    if (cur->_bisStarterPiece)
                        break;
                    cur = cur->_ParentMapPiece;
                }
                std::reverse(chain.begin(), chain.end());
            }

            // If _ParentMapPiece chain was short/incomplete, order pieces via entry->exit snap chaining from starter piece.
            if (chain.size() < 3 && pieces.size() >= 3)
            {
                SDK::AMapPiece* startPiece = nullptr;
                for (SDK::AMapPiece* p : pieces)
                {
                    if (p->_bisStarterPiece)
                    {
                        startPiece = p;
                        break;
                    }
                }
                if (!startPiece && bHasStartPos)
                {
                    double bestSq = 1e30;
                    for (SDK::AMapPiece* p : pieces)
                    {
                        const double dSq = DistSq3D(p->K2_GetActorLocation(), startPos);
                        if (dSq < bestSq)
                        {
                            bestSq = dSq;
                            startPiece = p;
                        }
                    }
                }

                if (startPiece)
                {
                    chain.clear();
                    std::unordered_set<SDK::AMapPiece*> used;
                    SDK::AMapPiece* cur = startPiece;
                    while (cur && used.find(cur) == used.end() && chain.size() < 512)
                    {
                        used.insert(cur);
                        chain.push_back(cur);
                        if (cur == endPiece)
                            break;

                        const SDK::FVector curExit = cur->GetExitPointSnapLocation();
                        const SDK::FVector anchor = IsFiniteVec(curExit) ? curExit : cur->K2_GetActorLocation();
                        SDK::AMapPiece* nextPiece = nullptr;
                        double bestSq = (3500.0 * 3500.0);
                        for (SDK::AMapPiece* cand : pieces)
                        {
                            if (used.find(cand) != used.end())
                                continue;
                            const SDK::FVector candEntry = cand->GetEntryPointSnapLocation();
                            const SDK::FVector candPt = IsFiniteVec(candEntry) ? candEntry : cand->K2_GetActorLocation();
                            const double dSq = DistSq3D(anchor, candPt);
                            if (dSq < bestSq)
                            {
                                bestSq = dSq;
                                nextPiece = cand;
                            }
                        }
                        cur = nextPiece;
                    }
                }
            }

            if (chain.size() < 2)
                return false;

            std::vector<SDK::FVector> rawPts;
            rawPts.reserve(chain.size() * 3 + 2);
            for (SDK::AMapPiece* p : chain)
            {
                const SDK::FVector entry = p->GetEntryPointSnapLocation();
                const SDK::FVector center = p->K2_GetActorLocation();
                const SDK::FVector exit = p->GetExitPointSnapLocation();
                if (IsFiniteVec(entry) && (entry.X != 0.0 || entry.Y != 0.0 || entry.Z != 0.0))
                    rawPts.push_back(entry);
                if (IsFiniteVec(center))
                    rawPts.push_back(center);
                if (IsFiniteVec(exit) && (exit.X != 0.0 || exit.Y != 0.0 || exit.Z != 0.0))
                    rawPts.push_back(exit);
            }
            if (bHasFinishPos)
            {
                rawPts.push_back(finishPos);
            }

            if (rawPts.size() < 3)
                return false;

            FinalizeRoutePolyline(rawPts, ETrackRouteSource::MapPieceChain, bIsLapsMode, startPos, bHasStartPos, finishPos, bHasFinishPos);
            return g_TrackRoute.bInitialized;
        }

        bool TryBuildFromCheckpoints(
            SDK::AMarbleRaceGameState* gameState,
            bool bIsLapsMode,
            const SDK::FVector& startPos,
            bool bHasStartPos,
            const SDK::FVector& finishPos,
            bool bHasFinishPos)
        {
            std::vector<SDK::ACheckpoint*> cps;
            if (MemoryHelpers::IsValidLiveUObject(gameState) &&
                gameState->IsA(SDK::ALapsGameState::StaticClass()))
            {
                auto* lapsGS = static_cast<SDK::ALapsGameState*>(gameState);
                const int n = lapsGS->Checkpoints.Num();
                for (int i = 0; i < n; ++i)
                {
                    SDK::ACheckpoint* cp = lapsGS->Checkpoints[i];
                    if (MemoryHelpers::IsValidLiveUObject(cp) && !cp->IsActorBeingDestroyed())
                        cps.push_back(cp);
                }
            }

            if (cps.empty() && SDK::UObject::GObjects)
            {
                SDK::UClass* cpClass = SDK::ACheckpoint::StaticClass();
                if (cpClass)
                {
                    const int objCount = SDK::UObject::GObjects->Num();
                    for (int i = objCount - 1; i >= 0; --i)
                    {
                        if (i >= SDK::UObject::GObjects->Num())
                            break;
                        SDK::UObject* obj = SDK::UObject::GObjects->GetByIndex(i);
                        if (!MemoryHelpers::IsValidLiveUObject(obj) || !obj->IsA(cpClass))
                            continue;
                        auto* cp = static_cast<SDK::ACheckpoint*>(obj);
                        if (!cp->IsActorBeingDestroyed())
                            cps.push_back(cp);
                    }
                }
            }

            if (cps.size() < 2)
                return false;

            std::sort(cps.begin(), cps.end(), [](SDK::ACheckpoint* a, SDK::ACheckpoint* b)
            {
                if (a->bIsFinishLine != b->bIsFinishLine)
                    return !a->bIsFinishLine;
                return a->CheckpointNumber < b->CheckpointNumber;
            });

            std::vector<SDK::FVector> rawPts;
            rawPts.reserve(cps.size() + 2);
            if (bHasStartPos && !bIsLapsMode)
                rawPts.push_back(startPos);
            for (SDK::ACheckpoint* cp : cps)
            {
                const SDK::FVector loc = cp->K2_GetActorLocation();
                if (IsFiniteVec(loc))
                    rawPts.push_back(loc);
            }
            if (bIsLapsMode && !rawPts.empty())
                rawPts.push_back(rawPts.front());
            else if (bHasFinishPos)
                rawPts.push_back(finishPos);

            FinalizeRoutePolyline(rawPts, ETrackRouteSource::Checkpoints, bIsLapsMode, startPos, bHasStartPos, finishPos, bHasFinishPos);
            return g_TrackRoute.bInitialized;
        }

        bool TryBuildFromMapTiles(
            const SDK::FVector& startPos,
            bool bHasStartPos,
            const SDK::FVector& finishPos,
            bool bHasFinishPos)
        {
            if (!SDK::UObject::GObjects)
                return false;

            SDK::UClass* tileClass = SDK::AMapTile::StaticClass();
            if (!tileClass)
                return false;

            std::vector<SDK::AMapTile*> tiles;
            const int objCount = SDK::UObject::GObjects->Num();
            for (int i = objCount - 1; i >= 0; --i)
            {
                if (i >= SDK::UObject::GObjects->Num())
                    break;
                SDK::UObject* obj = SDK::UObject::GObjects->GetByIndex(i);
                if (!MemoryHelpers::IsValidLiveUObject(obj) || !obj->IsA(tileClass))
                    continue;
                auto* tile = static_cast<SDK::AMapTile*>(obj);
                if (tile->IsActorBeingDestroyed() || tile->bQueuedForDespawn || tile->bIsShortcut)
                    continue;
                tiles.push_back(tile);
            }

            if (tiles.size() < 2)
                return false;

            std::sort(tiles.begin(), tiles.end(), [](SDK::AMapTile* a, SDK::AMapTile* b)
            {
                return a->OriginalPathIndex < b->OriginalPathIndex;
            });

            std::vector<SDK::FVector> rawPts;
            rawPts.reserve(tiles.size() + 1);
            for (SDK::AMapTile* t : tiles)
            {
                const SDK::FVector loc = t->K2_GetActorLocation();
                if (IsFiniteVec(loc))
                    rawPts.push_back(loc);
            }
            if (bHasFinishPos)
                rawPts.push_back(finishPos);

            FinalizeRoutePolyline(rawPts, ETrackRouteSource::MapTiles, false, startPos, bHasStartPos, finishPos, bHasFinishPos);
            return g_TrackRoute.bInitialized;
        }

        void EnsureTrackRouteBuilt(
            SDK::AMarbleRaceGameMode* gameMode,
            SDK::AMarbleRaceGameState* gameState,
            SDK::AFinishLine* finishLine,
            bool bForceRebuild)
        {
            const auto now = std::chrono::steady_clock::now();
            const bool bGameModeChanged = (g_TrackRoute.BuiltForGameMode.GetIfValid() != gameMode);
            const bool bMapTilesNeedRefresh =
                g_TrackRoute.bInitialized &&
                g_TrackRoute.Source == ETrackRouteSource::MapTiles &&
                (now - g_TrackRoute.BuiltAt) >= std::chrono::milliseconds(1500);

            if (!bForceRebuild && !bGameModeChanged && g_TrackRoute.bInitialized && !bMapTilesNeedRefresh)
                return;

            if (!bForceRebuild && !bGameModeChanged && !bMapTilesNeedRefresh &&
                g_TrackRoute.LastBuildAttempt != std::chrono::steady_clock::time_point{} &&
                (now - g_TrackRoute.LastBuildAttempt) < std::chrono::milliseconds(1000))
            {
                return;
            }

            if (bGameModeChanged || bForceRebuild)
            {
                g_TrackRoute.MarbleHints.clear();
            }

            g_TrackRoute.bInitialized = false;
            g_TrackRoute.Points.clear();
            g_TrackRoute.Source = ETrackRouteSource::None;
            g_TrackRoute.TotalLengthCm = 0.0f;
            g_TrackRoute.FinishDistCm = 0.0f;
            g_TrackRoute.LastBuildAttempt = now;
            g_TrackRoute.BuiltForGameMode.Store(gameMode);

            const bool bIsLapsMode = MemoryHelpers::IsValidLiveUObject(gameMode) &&
                gameMode->IsA(SDK::AMarbleLapsRaceGameMode::StaticClass());

            SDK::FVector startPos{};
            bool bHasStartPos = false;
            if (MemoryHelpers::IsValidLiveUObject(gameState) &&
                MemoryHelpers::IsValidLiveUObject(gameState->StartPiece))
            {
                startPos = gameState->StartPiece->K2_GetActorLocation();
                bHasStartPos = IsFiniteVec(startPos);
            }

            SDK::FVector finishPos{};
            bool bHasFinishPos = false;
            if (MemoryHelpers::IsValidLiveUObject(finishLine))
            {
                finishPos = finishLine->K2_GetActorLocation();
                bHasFinishPos = IsFiniteVec(finishPos);
            }
            else if (MemoryHelpers::IsValidLiveUObject(gameState) &&
                     MemoryHelpers::IsValidLiveUObject(gameState->FinishPiece))
            {
                finishPos = gameState->FinishPiece->K2_GetActorLocation();
                bHasFinishPos = IsFiniteVec(finishPos);
            }

            bool bBuilt = TryBuildFromRouteProvider(gameState, bIsLapsMode, startPos, bHasStartPos, finishPos, bHasFinishPos);
            if (!bBuilt)
                bBuilt = TryBuildFromSplineActor(gameState, bIsLapsMode, startPos, bHasStartPos, finishPos, bHasFinishPos);
            if (!bBuilt)
                bBuilt = TryBuildFromMapPieces(gameState, bIsLapsMode, startPos, bHasStartPos, finishPos, bHasFinishPos);
            if (!bBuilt)
                bBuilt = TryBuildFromCheckpoints(gameState, bIsLapsMode, startPos, bHasStartPos, finishPos, bHasFinishPos);
            if (!bBuilt)
                bBuilt = TryBuildFromMapTiles(startPos, bHasStartPos, finishPos, bHasFinishPos);

            if (bBuilt)
            {
                if (!bMapTilesNeedRefresh)
                {
                    Logger::Printf("[TrackPlacement] Built track route (source=%s, samples=%zu, length=%.1fm, finishAt=%.1fm, loop=%d)\n",
                        TrackRouteSourceToString(g_TrackRoute.Source),
                        g_TrackRoute.Points.size(),
                        g_TrackRoute.TotalLengthCm / 100.0f,
                        g_TrackRoute.FinishDistCm / 100.0f,
                        g_TrackRoute.bIsClosedLoop ? 1 : 0);
                }
            }
            else if (bHasFinishPos)
            {
                g_TrackRoute.Source = ETrackRouteSource::DirectFallback;
                g_TrackRoute.BuiltAt = now;
            }
        }

        bool ComputeTrackDistanceLeftForMarble(
            SDK::AMarble* marble,
            SDK::AMarbleRaceGameMode* gameMode,
            SDK::AFinishLine* finishLine,
            float& outDistanceMeters,
            float& outNormalizedProgress)
        {
            outDistanceMeters = -1.0f;
            outNormalizedProgress = 0.0f;

            if (!MemoryHelpers::IsValidLiveUObject(marble))
                return false;

            const SDK::FVector marbleLoc = GetMarblePosFast(marble);
            if (!IsFiniteVec(marbleLoc))
                return false;

            const auto now = std::chrono::steady_clock::now();

            if (g_TrackRoute.bInitialized && g_TrackRoute.Points.size() >= 2 && g_TrackRoute.FinishDistCm > 50.0f)
            {
                float alongCm = 0.0f;
                double perpSq = 1e30;
                bool bProjected = false;

                auto hintIt = g_TrackRoute.MarbleHints.find(marble->Index);
                const bool bHasFreshHint =
                    (hintIt != g_TrackRoute.MarbleHints.end()) &&
                    (hintIt->second.MarblePtr == marble) &&
                    ((now - hintIt->second.LastUpdated) < std::chrono::seconds(4));

                if (bHasFreshHint)
                {
                    const float prevDist = hintIt->second.LastDistCm;
                    // Local search window along track prevents snapping across vertically stacked spiral turns!
                    const float winMin = (std::max)(0.0f, prevDist - 650.0f);
                    const float winMax = (std::min)(g_TrackRoute.TotalLengthCm, prevDist + 3200.0f);
                    if (ProjectPointOntoPolyline(g_TrackRoute.Points, marbleLoc, true, winMin, winMax, alongCm, perpSq) &&
                        perpSq <= (1500.0 * 1500.0))
                    {
                        bProjected = true;
                    }
                    else if (g_TrackRoute.bIsClosedLoop && prevDist >= g_TrackRoute.TotalLengthCm - 2400.0f)
                    {
                        // Handle lap wrap-around from end of loop back to start of loop.
                        float wrapAlong = 0.0f;
                        double wrapPerpSq = 1e30;
                        if (ProjectPointOntoPolyline(g_TrackRoute.Points, marbleLoc, true, 0.0f, 2400.0f, wrapAlong, wrapPerpSq) &&
                            wrapPerpSq < perpSq && wrapPerpSq <= (1500.0 * 1500.0))
                        {
                            alongCm = wrapAlong;
                            perpSq = wrapPerpSq;
                            bProjected = true;
                        }
                    }
                }

                if (!bProjected)
                {
                    bProjected = ProjectPointOntoPolyline(
                        g_TrackRoute.Points,
                        marbleLoc,
                        false,
                        0.0f,
                        g_TrackRoute.TotalLengthCm,
                        alongCm,
                        perpSq);
                }

                if (bProjected)
                {
                    g_TrackRoute.MarbleHints[marble->Index] = MarbleProgressHint{ marble, alongCm, now };

                    float remainingCm = (std::max)(0.0f, g_TrackRoute.FinishDistCm - alongCm);
                    float totalRaceCm = g_TrackRoute.FinishDistCm;

                    if (g_TrackRoute.bIsClosedLoop &&
                        MemoryHelpers::IsValidLiveUObject(gameMode) &&
                        gameMode->IsA(SDK::AMarbleLapsRaceGameMode::StaticClass()) &&
                        marble->IsA(SDK::AMarbleLapsMarble::StaticClass()))
                    {
                        auto* lapsMode = static_cast<SDK::AMarbleLapsRaceGameMode*>(gameMode);
                        auto* lapsMarble = static_cast<SDK::AMarbleLapsMarble*>(marble);
                        const int reqLaps = (std::max)(1, lapsMode->RequiredLaps);
                        const int curLap = std::clamp(lapsMarble->Lap > 0 ? lapsMarble->Lap : 1, 1, reqLaps);
                        const float lapLen = g_TrackRoute.TotalLengthCm;

                        float clampedAlongLap = alongCm;
                        // Avoid false 0m remaining if marble is still near start line on early checkpoint.
                        if (lapsMarble->Checkpoint <= 1 && clampedAlongLap > lapLen * 0.80f)
                        {
                            clampedAlongLap = 0.0f;
                        }

                        const int remainingFullLaps = (std::max)(0, reqLaps - curLap);
                        remainingCm = static_cast<float>(remainingFullLaps) * lapLen + (std::max)(0.0f, lapLen - clampedAlongLap);
                        totalRaceCm = static_cast<float>(reqLaps) * lapLen;
                    }

                    outDistanceMeters = remainingCm / 100.0f;
                    outNormalizedProgress = (totalRaceCm > 1.0f)
                        ? std::clamp(1.0f - (remainingCm / totalRaceCm), 0.0f, 1.0f)
                        : 0.0f;
                    return true;
                }
            }

            // Fallback to direct 3D distance ONLY when no track spline/pieces/checkpoints exist.
            if (MemoryHelpers::IsValidLiveUObject(finishLine))
            {
                const SDK::FVector finPos = finishLine->K2_GetActorLocation();
                if (IsFiniteVec(finPos))
                {
                    const double distCm = std::sqrt(DistSq3D(marbleLoc, finPos));
                    if (std::isfinite(distCm))
                    {
                        outDistanceMeters = static_cast<float>(distCm / 100.0);
                        outNormalizedProgress = 0.0f;
                        return true;
                    }
                }
            }

            return false;
        }

        void CollectFinishedOrderNames(
            SDK::AFinishLine* finishLine,
            std::vector<std::string>& outOrderedNames,
            std::unordered_set<SDK::AMarble*>& outFinishedMarblePtrs)
        {
            outOrderedNames.clear();
            outFinishedMarblePtrs.clear();
            if (!MemoryHelpers::IsValidLiveUObject(finishLine))
                return;

            auto addUniqueName = [&](const std::string& raw)
            {
                const std::string trimmed = TrimAsciiWhitespace(raw);
                if (trimmed.empty())
                    return;
                for (const auto& existing : outOrderedNames)
                {
                    if (EqualsIgnoreCase(existing, trimmed))
                        return;
                }
                outOrderedNames.push_back(trimmed);
            };

            const int finishedCount = finishLine->PlayersFinished.Num();
            for (int i = 0; i < finishedCount; ++i)
            {
                const SDK::FString& entry = finishLine->PlayersFinished[i];
                if (!entry.IsValid())
                    continue;
                const std::wstring wStr = entry.ToWString();
                std::string clean = CleanPlayerNameUtf8(wStr);
                if (clean.empty())
                    clean = WideToUtf8(wStr);
                addUniqueName(clean);
            }

            SDK::UClass* bullseyeClass = SDK::ABullseyeFinish::StaticClass();
            if (bullseyeClass && finishLine->IsA(bullseyeClass))
            {
                auto* bullseye = static_cast<SDK::ABullseyeFinish*>(finishLine);
                const int bmCount = bullseye->FinishedMarbles.Num();
                for (int i = 0; i < bmCount; ++i)
                {
                    SDK::AMarble* m = bullseye->FinishedMarbles[i];
                    if (MemoryHelpers::IsValidLiveUObject(m))
                    {
                        outFinishedMarblePtrs.insert(m);
                        addUniqueName(ExtractMarbleNameUtf8(m));
                    }
                }
            }
        }

        bool HasFinishedTag(SDK::AMarble* marble)
        {
            if (!MemoryHelpers::IsValidLiveUObject(marble) || !MemoryHelpers::IsValidLiveUObject(marble->PlayerState))
                return false;

            SDK::UClass* mosPsClass = SDK::AMOSPlayerState::StaticClass();
            if (!mosPsClass || !marble->PlayerState->IsA(mosPsClass))
                return false;

            auto* mosPs = static_cast<SDK::AMOSPlayerState*>(marble->PlayerState);
            const int tagCount = mosPs->GameplayTags.GameplayTags.Num();
            for (int i = 0; i < tagCount; ++i)
            {
                const std::string tagStr = mosPs->GameplayTags.GameplayTags[i].TagName.ToString();
                if (tagStr.find("finish") != std::string::npos ||
                    tagStr.find("Finish") != std::string::npos ||
                    tagStr.find("complete") != std::string::npos ||
                    tagStr.find("Complete") != std::string::npos)
                {
                    return true;
                }
            }
            return false;
        }

        void ReadWinnerWidgetEntries(SDK::URaceWinnerWidgetY2* winnerWidget, std::vector<CachedPodiumEntry>& outEntries)
        {
            if (!MemoryHelpers::IsValidLiveUObject(winnerWidget))
                return;

            const int podiumCount = winnerWidget->PodiumNames.Num();
            const int timesCount = winnerWidget->PodiumTimes.Num();
            for (int i = 0; i < podiumCount; ++i)
            {
                SDK::UCommonTextBlock* nameBlock = winnerWidget->PodiumNames[i];
                std::string rawName = GetWidgetTextUtf8(nameBlock);
                if (rawName.empty())
                    continue;

                std::string cleanName = CleanPlayerNameUtf8(Utf8ToWide(rawName));
                if (cleanName.empty())
                    cleanName = rawName;
                if (cleanName.empty())
                    continue;

                CachedPodiumEntry entry{};
                entry.Rank = i + 1;
                entry.Name = std::move(cleanName);
                if (i < timesCount)
                {
                    entry.TimeText = GetWidgetTextUtf8(winnerWidget->PodiumTimes[i]);
                }
                outEntries.push_back(std::move(entry));
            }

            if (!outEntries.empty())
                return;

            std::string winnerName;
            if (winnerWidget->Winner.IsValid())
            {
                winnerName = CleanPlayerNameUtf8(winnerWidget->Winner.ToWString());
            }
            if (winnerName.empty())
            {
                std::string uiWinner = GetWidgetTextUtf8(winnerWidget->WinnerNameTextBlock);
                if (!uiWinner.empty())
                {
                    winnerName = CleanPlayerNameUtf8(Utf8ToWide(uiWinner));
                    if (winnerName.empty())
                        winnerName = uiWinner;
                }
            }

            if (!winnerName.empty())
            {
                CachedPodiumEntry entry{};
                entry.Rank = 1;
                entry.Name = std::move(winnerName);
                entry.TimeText = GetWidgetTextUtf8(winnerWidget->WinningTimeTextBlock);
                outEntries.push_back(std::move(entry));
            }
        }
    }

    namespace Internal
    {
        void ResetCachedWinnerSnapshot()
        {
            g_CachedWinnerPodium.clear();
        }

        void ResetTrackPlacementCache()
        {
            g_TrackRoute.bInitialized = false;
            g_TrackRoute.Source = ETrackRouteSource::None;
            g_TrackRoute.bIsClosedLoop = false;
            g_TrackRoute.TotalLengthCm = 0.0f;
            g_TrackRoute.FinishDistCm = 0.0f;
            g_TrackRoute.Points.clear();
            g_TrackRoute.BuiltAt = {};
            g_TrackRoute.LastBuildAttempt = {};
            g_TrackRoute.BuiltForGameMode.Reset();
            g_TrackRoute.MarbleHints.clear();
            g_TrackRoute.LastPlacement = InternalPlacementSnapshot{};
            g_TrackRoute.LastPlacementUpdate = {};
        }
    }

    const char* TrackRouteSourceToString(ETrackRouteSource source)
    {
        switch (source)
        {
        case ETrackRouteSource::RouteProvider: return "RouteProvider";
        case ETrackRouteSource::SplineActor: return "SplineActor";
        case ETrackRouteSource::MapPieceChain: return "MapPieceChain";
        case ETrackRouteSource::Checkpoints: return "Checkpoints";
        case ETrackRouteSource::MapTiles: return "MapTiles";
        case ETrackRouteSource::DirectFallback: return "DirectFallback";
        case ETrackRouteSource::None:
        default: return "None";
        }
    }

    void ResetInternalPlacementCache()
    {
        ResetTrackPlacementCache();
    }

    const InternalPlacementSnapshot& GetInternalPlacementList()
    {
        return g_TrackRoute.LastPlacement;
    }

    bool GetInternalTrackDistanceLeftMeters(SDK::AMarble* marble, float& outDistanceMeters, float* outNormalizedProgress)
    {
        outDistanceMeters = -1.0f;
        if (outNormalizedProgress)
            *outNormalizedProgress = 0.0f;

        if (!MemoryHelpers::IsValidLiveUObject(marble))
            return false;

        SDK::AMarbleRaceGameMode* gameMode = GetMarbleGameMode();
        if (!MemoryHelpers::IsValidLiveUObject(gameMode))
            return false;

        SDK::AMarbleRaceGameState* gameState = GetActiveRaceGameState(gameMode);
        SDK::AFinishLine* finishLine = GetFinishLineActor(gameMode, gameState);
        EnsureTrackRouteBuilt(gameMode, gameState, finishLine, false);

        // Only claim track-route distance when an actual route exists (callers can still fall back cleanly).
        if (!g_TrackRoute.bInitialized && g_TrackRoute.Source != ETrackRouteSource::DirectFallback)
            return false;

        float normProg = 0.0f;
        if (!ComputeTrackDistanceLeftForMarble(marble, gameMode, finishLine, outDistanceMeters, normProg))
            return false;

        if (outNormalizedProgress)
            *outNormalizedProgress = normProg;
        return true;
    }

    bool UpdateInternalPlacementList(InternalPlacementSnapshot* outSnapshot, bool bForceRebuildRoute)
    {
        SDK::AMarbleRaceGameMode* gameMode = GetMarbleGameMode();
        if (!MemoryHelpers::IsValidLiveUObject(gameMode))
        {
            if (outSnapshot)
                *outSnapshot = InternalPlacementSnapshot{};
            return false;
        }

        const auto now = std::chrono::steady_clock::now();
        if (!bForceRebuildRoute &&
            g_TrackRoute.LastPlacement.bValid &&
            g_TrackRoute.BuiltForGameMode.GetIfValid() == gameMode &&
            g_TrackRoute.LastPlacementUpdate != std::chrono::steady_clock::time_point{} &&
            (now - g_TrackRoute.LastPlacementUpdate) < std::chrono::milliseconds(100))
        {
            if (outSnapshot)
                *outSnapshot = g_TrackRoute.LastPlacement;
            return true;
        }

        SDK::AMarbleRaceGameState* gameState = GetActiveRaceGameState(gameMode);
        SDK::AFinishLine* finishLine = GetFinishLineActor(gameMode, gameState);
        EnsureTrackRouteBuilt(gameMode, gameState, finishLine, bForceRebuildRoute);

        const bool bIsLapsMode = gameMode->IsA(SDK::AMarbleLapsRaceGameMode::StaticClass());
        SDK::UClass* marbleClass = SDK::AMarble::StaticClass();
        SDK::UClass* lapsMarbleClass = SDK::AMarbleLapsMarble::StaticClass();

        InternalPlacementSnapshot snap{};
        snap.bValid = true;
        snap.RouteSource = g_TrackRoute.Source;
        snap.TotalTrackLengthMeters = g_TrackRoute.FinishDistCm / 100.0f;

        // 1. Add finished players first in exact finish order.
        std::vector<std::string> finishedNames;
        std::unordered_set<SDK::AMarble*> finishedPtrs;
        CollectFinishedOrderNames(finishLine, finishedNames, finishedPtrs);

        for (const std::string& finName : finishedNames)
        {
            TrackPlacementEntry e{};
            e.Name = finName;
            e.bFinished = true;
            e.TrackDistanceLeftMeters = 0.0f;
            e.TrackProgressNormalized = 1.0f;
            e.SpeedMetersPerSec = 0.0f;
            snap.Entries.push_back(std::move(e));
        }
        snap.FinishedCount = static_cast<int>(snap.Entries.size());

        auto isNameAlreadyFinished = [&](const std::string& candidate) -> bool
        {
            if (candidate.empty())
                return false;
            for (const auto& fn : finishedNames)
            {
                if (EqualsIgnoreCase(fn, candidate))
                    return true;
            }
            return false;
        };

        // 2. Collect all active (alive, unfinished) marbles and compute track distance remaining.
        std::vector<TrackPlacementEntry> activeEntries;
        std::unordered_set<SDK::AMarble*> seenMarbles;

        if (marbleClass && SDK::UObject::GObjects)
        {
            const int objCount = SDK::UObject::GObjects->Num();
            for (int i = objCount - 1; i >= 0; --i)
            {
                if (i >= SDK::UObject::GObjects->Num())
                    break;

                SDK::UObject* obj = SDK::UObject::GObjects->GetByIndex(i);
                if (!MemoryHelpers::IsValidLiveUObject(obj) || !obj->IsA(marbleClass))
                    continue;

                auto* marble = static_cast<SDK::AMarble*>(obj);
                if (seenMarbles.find(marble) != seenMarbles.end())
                    continue;
                seenMarbles.insert(marble);

                if (IsMarbleInactiveOrGhost(marble))
                    continue;

                if (finishedPtrs.find(marble) != finishedPtrs.end() || HasFinishedTag(marble))
                    continue;

                std::string name = ExtractMarbleNameUtf8(marble);
                if (name.empty())
                    continue;
                if (isNameAlreadyFinished(name))
                    continue;

                TrackPlacementEntry e{};
                e.Name = std::move(name);
                e.Marble = marble;
                e.bFinished = false;

                const SDK::FVector vel = marble->GetVelocity();
                const double speedSq = vel.X * vel.X + vel.Y * vel.Y + vel.Z * vel.Z;
                if (speedSq >= 0.0 && std::isfinite(speedSq))
                {
                    e.SpeedMetersPerSec = static_cast<float>(std::sqrt(speedSq) / 100.0);
                }

                if (lapsMarbleClass && marble->IsA(lapsMarbleClass))
                {
                    auto* lm = static_cast<SDK::AMarbleLapsMarble*>(marble);
                    e.bIsLapsMarble = true;
                    e.Lap = lm->Lap;
                    e.Checkpoint = lm->Checkpoint;
                }

                float distLeftM = -1.0f;
                float normProg = 0.0f;
                if (ComputeTrackDistanceLeftForMarble(marble, gameMode, finishLine, distLeftM, normProg))
                {
                    e.TrackDistanceLeftMeters = distLeftM;
                    e.TrackProgressNormalized = normProg;
                }

                activeEntries.push_back(std::move(e));
            }
        }

        // 3. Sort active marbles by remaining track distance (smallest remaining distance = closest to finish = 1st!).
        std::sort(activeEntries.begin(), activeEntries.end(), [bIsLapsMode](const TrackPlacementEntry& a, const TrackPlacementEntry& b)
        {
            if (bIsLapsMode && a.bIsLapsMarble && b.bIsLapsMarble && a.Lap != b.Lap)
            {
                return a.Lap > b.Lap;
            }

            const bool aHasDist = (a.TrackDistanceLeftMeters >= 0.0f);
            const bool bHasDist = (b.TrackDistanceLeftMeters >= 0.0f);
            if (aHasDist != bHasDist)
                return aHasDist;

            if (aHasDist && std::abs(a.TrackDistanceLeftMeters - b.TrackDistanceLeftMeters) > 0.05f)
            {
                return a.TrackDistanceLeftMeters < b.TrackDistanceLeftMeters;
            }

            if (bIsLapsMode && a.bIsLapsMarble && b.bIsLapsMarble && a.Checkpoint != b.Checkpoint)
            {
                return a.Checkpoint > b.Checkpoint;
            }

            if (std::abs(a.SpeedMetersPerSec - b.SpeedMetersPerSec) > 0.05f)
            {
                return a.SpeedMetersPerSec > b.SpeedMetersPerSec;
            }

            return a.Name < b.Name;
        });

        snap.ActiveCount = static_cast<int>(activeEntries.size());
        for (auto& ae : activeEntries)
        {
            snap.Entries.push_back(std::move(ae));
        }

        // 4. Assign 1-based ranks and exact track-distance gaps between consecutive racers.
        for (size_t i = 0; i < snap.Entries.size(); ++i)
        {
            snap.Entries[i].Rank = static_cast<int>(i) + 1;
            if (i > 0 &&
                !snap.Entries[i].bFinished &&
                !snap.Entries[i - 1].bFinished &&
                snap.Entries[i].TrackDistanceLeftMeters >= 0.0f &&
                snap.Entries[i - 1].TrackDistanceLeftMeters >= 0.0f)
            {
                snap.Entries[i].GapToAheadMeters = (std::max)(
                    0.0f,
                    snap.Entries[i].TrackDistanceLeftMeters - snap.Entries[i - 1].TrackDistanceLeftMeters);
            }
        }

        g_TrackRoute.LastPlacement = snap;
        g_TrackRoute.LastPlacementUpdate = now;

        if (outSnapshot)
            *outSnapshot = snap;
        return true;
    }

    SDK::AMarble* FindMarbleAtInternalPlacement(int position)
    {
        if (position < 1)
            return nullptr;

        InternalPlacementSnapshot snap{};
        if (!UpdateInternalPlacementList(&snap, false) || !snap.bValid)
            return nullptr;

        if (static_cast<size_t>(position) <= snap.Entries.size())
        {
            SDK::AMarble* candidate = snap.Entries[static_cast<size_t>(position - 1)].Marble;
            if (MemoryHelpers::IsValidLiveUObject(candidate) && !IsMarbleInactiveOrGhost(candidate))
            {
                return candidate;
            }
        }

        // If the requested rank already finished & despawned, pick the Nth active marble if available.
        int activeOrdinal = 0;
        for (const auto& e : snap.Entries)
        {
            if (e.bFinished || !MemoryHelpers::IsValidLiveUObject(e.Marble) || IsMarbleInactiveOrGhost(e.Marble))
                continue;
            activeOrdinal++;
            if (activeOrdinal == position)
                return e.Marble;
        }
        return nullptr;
    }

    void CaptureWinnerWidgetResultsSnapshot()
    {
        SDK::URaceWinnerWidgetY2* winnerWidget = FindVisibleRaceWinnerWidget();
        if (!winnerWidget)
        {
            SDK::AMarbleRaceHUDY2* HUD = GetActiveMarbleHUD();
            if (MemoryHelpers::IsValidLiveUObject(HUD) &&
                MemoryHelpers::IsValidLiveUObject(HUD->MarbleRaceWidget) &&
                MemoryHelpers::IsValidLiveUObject(HUD->MarbleRaceWidget->RaceWinnerWidget))
            {
                winnerWidget = HUD->MarbleRaceWidget->RaceWinnerWidget;
            }
        }

        if (!winnerWidget)
            return;

        std::vector<CachedPodiumEntry> snapshot;
        ReadWinnerWidgetEntries(winnerWidget, snapshot);
        if (!snapshot.empty())
        {
            g_CachedWinnerPodium = std::move(snapshot);
        }
    }

    bool HasRaceResultsPopulated()
    {
        SDK::URaceResultsWidgetY2* resultsWidget = nullptr;
        SDK::AMarbleRaceHUDY2* HUD = GetActiveMarbleHUD();
        if (MemoryHelpers::IsValidLiveUObject(HUD) &&
            MemoryHelpers::IsValidLiveUObject(HUD->MarbleRaceWidget) &&
            MemoryHelpers::IsValidLiveUObject(HUD->MarbleRaceWidget->RaceResultsWidget))
        {
            resultsWidget = HUD->MarbleRaceWidget->RaceResultsWidget;
        }
        if (!resultsWidget)
        {
            resultsWidget = GetActiveRaceResultsWidget();
        }
        if (!MemoryHelpers::IsValidLiveUObject(resultsWidget))
        {
            return false;
        }
        if (MemoryHelpers::IsValidLiveUObject(resultsWidget->RaceResultsListView) &&
            resultsWidget->RaceResultsListView->ListItems.Num() > 0)
        {
            return true;
        }
        return resultsWidget->PendingResultRevealItems.Num() > 0;
    }

    bool IsRaceActuallyFinished(std::string* outReason)
    {
        SDK::AMarbleRaceGameMode* GameMode = GetMarbleGameMode();
        if (!MemoryHelpers::IsValidLiveUObject(GameMode))
            return false;

        const bool bWinnerVisible = IsRaceWinnerWidgetVisible();
        const bool bResultsVisible = IsRaceResultsWidgetVisible();
        const bool bFlagFinished = GameMode->bRaceFinished;

        SDK::UClass* survivalModeClass = SDK::AProceduralSurvivalGameMode::StaticClass();
        const bool bIsSurvival = (survivalModeClass != nullptr && GameMode->IsA(survivalModeClass));
        int survivorsRemaining = -1;
        int piecesSurvived = -1;
        if (bIsSurvival)
        {
            SDK::AMarbleRaceGameState* baseGS = GetActiveRaceGameState(GameMode);
            SDK::UClass* survivalStateClass = SDK::AProceduralSurvivalGameState::StaticClass();
            if (MemoryHelpers::IsValidLiveUObject(baseGS) &&
                survivalStateClass != nullptr &&
                baseGS->IsA(survivalStateClass))
            {
                auto* survivalGS = static_cast<SDK::AProceduralSurvivalGameState*>(baseGS);
                survivorsRemaining = survivalGS->SurvivorsRemaining;
                piecesSurvived = survivalGS->PiecesSurvived;
            }
        }

        bool bFinished = false;
        if (bWinnerVisible || bResultsVisible)
        {
            bFinished = true;
        }
        else if (bFlagFinished)
        {
            if (!bIsSurvival || survivorsRemaining <= 0)
            {
                bFinished = true;
            }
        }

        if (bFinished && outReason)
        {
            const std::string modeName = GameMode->Class ? GameMode->Class->GetName() : "<unknown>";
            char buf[256];
            snprintf(buf, sizeof(buf),
                "mode=%s bRaceFinished=%d joined=%d finished=%d dead=%d winnerVis=%d resultsVis=%d survival=%d survivors=%d pieces=%d",
                modeName.c_str(),
                bFlagFinished ? 1 : 0,
                GameMode->PlayersJoined,
                GameMode->PlayersFinished,
                GameMode->PlayersEliminated,
                bWinnerVisible ? 1 : 0,
                bResultsVisible ? 1 : 0,
                bIsSurvival ? 1 : 0,
                survivorsRemaining,
                piecesSurvived);
            *outReason = buf;
        }

        return bFinished;
    }

    std::vector<RaceResult> ExtractResultsFromListView(int maxPlayersToFetch)
    {
        if (maxPlayersToFetch <= 0)
            return {};

        std::vector<RaceResult> resultsArray(maxPlayersToFetch);
        SDK::URaceResultsWidgetY2* resultsWidget = nullptr;
        SDK::AMarbleRaceHUDY2* HUD = GetActiveMarbleHUD();
        if (MemoryHelpers::IsValidLiveUObject(HUD) &&
            MemoryHelpers::IsValidLiveUObject(HUD->MarbleRaceWidget) &&
            MemoryHelpers::IsValidLiveUObject(HUD->MarbleRaceWidget->RaceResultsWidget))
        {
            resultsWidget = HUD->MarbleRaceWidget->RaceResultsWidget;
        }
        if (!resultsWidget)
        {
            resultsWidget = GetActiveRaceResultsWidget();
        }

        if (!MemoryHelpers::IsValidLiveUObject(resultsWidget))
        {
            Logger::Printf("[Action Function]: Could not find active Race Results Widget.\n");
            return resultsArray;
        }

        auto tryReadFStringAt = [](uintptr_t fstringAddr, std::wstring& outStr) -> bool
        {
            wchar_t* strPtr = nullptr;
            int32_t strCount = 0;
            if (!MemoryHelpers::SafeCopyMemory(&strPtr, reinterpret_cast<void*>(fstringAddr), sizeof(strPtr)))
                return false;
            if (!MemoryHelpers::SafeCopyMemory(&strCount, reinterpret_cast<void*>(fstringAddr + sizeof(void*)), sizeof(strCount)))
                return false;

            if (strPtr == nullptr || strCount <= 1 || strCount > 128)
                return false;

            wchar_t tempBuffer[128] = { 0 };
            const size_t charCount = static_cast<size_t>(strCount - 1);
            const size_t bytesToCopy = charCount * sizeof(wchar_t);
            if (!MemoryHelpers::SafeCopyMemory(tempBuffer, strPtr, bytesToCopy))
                return false;

            tempBuffer[charCount] = L'\0';
            outStr.assign(tempBuffer, wcsnlen(tempBuffer, charCount));
            return !outStr.empty();
        };

        auto ingestEntryObject = [&](SDK::UObject* rawItem)
        {
            int32_t d = 0;
            float df = 0.0f;
            if (!rawItem ||
                !MemoryHelpers::SafeRead4Bytes(reinterpret_cast<uintptr_t>(rawItem), &d, &df) ||
                rawItem->IsDefaultObject() ||
                !rawItem->IsA(SDK::UPlayerRaceResultEntryDataObject::StaticClass()))
            {
                return;
            }

            const uintptr_t baseAddr = reinterpret_cast<uintptr_t>(rawItem);
            int32_t rank = 0;
            float metricValue = 0.0f;
            int32_t statusFlag = 0;

            if (!MemoryHelpers::SafeCopyMemory(&rank, reinterpret_cast<void*>(baseAddr + 0xC8), sizeof(rank)) ||
                !MemoryHelpers::SafeCopyMemory(&metricValue, reinterpret_cast<void*>(baseAddr + 0xCC), sizeof(metricValue)) ||
                !MemoryHelpers::SafeCopyMemory(&statusFlag, reinterpret_cast<void*>(baseAddr + 0xF0), sizeof(statusFlag)))
            {
                return;
            }

            const int placementIndex = rank - 1;
            if (placementIndex >= 0 && placementIndex < maxPlayersToFetch && !resultsArray[placementIndex].bIsValid)
            {
                resultsArray[placementIndex].Rank = rank;
                resultsArray[placementIndex].RaceTime = (statusFlag > 0) ? metricValue : -1.0f;

                std::wstring playerName;
                bool bNameFound = tryReadFStringAt(baseAddr + 0x38, playerName);
                if (!bNameFound)
                {
                    bNameFound = tryReadFStringAt(baseAddr + 0x28, playerName);
                }

                resultsArray[placementIndex].PlayerName = bNameFound ? std::move(playerName) : L"Unknown";
                resultsArray[placementIndex].bIsValid = true;
            }
        };

        if (MemoryHelpers::IsValidLiveUObject(resultsWidget->RaceResultsListView))
        {
            auto* listView = resultsWidget->RaceResultsListView;
            const int totalPlayers = listView->ListItems.Num();
            for (int i = 0; i < totalPlayers; ++i)
            {
                ingestEntryObject(listView->ListItems[i]);
            }
        }

        const int pendingCount = resultsWidget->PendingResultRevealItems.Num();
        for (int i = 0; i < pendingCount; ++i)
        {
            ingestEntryObject(resultsWidget->PendingResultRevealItems[i]);
        }

        return resultsArray;
    }

    std::string ProcessRaceResults(const int playersWanted)
    {
        if (playersWanted <= 0)
            return "[Action Function]: Invalid player count requested.";

        std::vector<RaceResult> topPlayers = ExtractResultsFromListView(playersWanted);
        std::string finalResults;
        Logger::Printf("\n========== RACE RESULTS ==========\n");

        int validCount = 0;
        const int countToCheck = static_cast<int>(topPlayers.size());
        for (int i = 0; i < countToCheck; ++i)
        {
            if (topPlayers[i].bIsValid)
            {
                if (validCount > 0)
                {
                    finalResults.append(" | ");
                }
                validCount++;
                std::string playerNameStr = CleanPlayerNameUtf8(topPlayers[i].PlayerName);
                if (playerNameStr.empty())
                    playerNameStr = "Unknown";

                finalResults.append("#");
                finalResults.append(std::to_string(topPlayers[i].Rank));
                finalResults.append(": ");
                finalResults.append(playerNameStr);

                // Add Race Time nicely formatted
                if (topPlayers[i].RaceTime > 0.0f)
                {
                    char timeBuf[64];
                    // Format float to 2 decimal places (e.g., 65.43s)
                    snprintf(timeBuf, sizeof(timeBuf), " - Time: %.2fs", topPlayers[i].RaceTime);
                    finalResults.append(timeBuf);
                }
                else
                {
                    finalResults.append(" - DNF"); // Did Not Finish
                }
            }
        }

        if (validCount > 0)
        {
            return finalResults;
        }

        // Fallback 1: Winner/podium snapshot (e.g., Procedural Survival or solo runs where RaceResultsListView stays empty)
        CaptureWinnerWidgetResultsSnapshot();

        SDK::AMarbleRaceGameMode* GameMode = GetMarbleGameMode();
        SDK::UClass* survivalModeClass = SDK::AProceduralSurvivalGameMode::StaticClass();
        const bool bIsSurvival = (MemoryHelpers::IsValidLiveUObject(GameMode) &&
            survivalModeClass != nullptr &&
            GameMode->IsA(survivalModeClass));
        int piecesSurvived = -1;
        if (bIsSurvival)
        {
            SDK::AMarbleRaceGameState* baseGS = GetActiveRaceGameState(GameMode);
            SDK::UClass* survivalStateClass = SDK::AProceduralSurvivalGameState::StaticClass();
            if (MemoryHelpers::IsValidLiveUObject(baseGS) &&
                survivalStateClass != nullptr &&
                baseGS->IsA(survivalStateClass))
            {
                piecesSurvived = static_cast<SDK::AProceduralSurvivalGameState*>(baseGS)->PiecesSurvived;
            }
        }

        auto appendSurvivalSuffix = [&](std::string& out)
        {
            if (bIsSurvival && piecesSurvived >= 0)
            {
                out.append(" - Survival (");
                out.append(std::to_string(piecesSurvived));
                out.append(piecesSurvived == 1 ? " piece survived)" : " pieces survived)");
            }
        };

        if (!g_CachedWinnerPodium.empty())
        {
            const int limit = static_cast<int>(g_CachedWinnerPodium.size()) < playersWanted
                ? static_cast<int>(g_CachedWinnerPodium.size())
                : playersWanted;
            for (int i = 0; i < limit; ++i)
            {
                if (i > 0)
                    finalResults.append(" | ");
                finalResults.append("#");
                finalResults.append(std::to_string(g_CachedWinnerPodium[i].Rank));
                finalResults.append(": ");
                finalResults.append(g_CachedWinnerPodium[i].Name);
                if (!g_CachedWinnerPodium[i].TimeText.empty())
                {
                    finalResults.append(" - ");
                    finalResults.append(g_CachedWinnerPodium[i].TimeText);
                }
                else if (i == 0)
                {
                    appendSurvivalSuffix(finalResults);
                }
            }
            return finalResults;
        }

        // Fallback 2: Live scoreboard HUD entries
        const std::vector<RaceResult> liveBoard = ExtractLiveScoreboard(playersWanted);
        if (!liveBoard.empty())
        {
            for (size_t i = 0; i < liveBoard.size(); ++i)
            {
                if (i > 0)
                    finalResults.append(" | ");
                std::string playerNameStr = CleanPlayerNameUtf8(liveBoard[i].PlayerName);
                if (playerNameStr.empty())
                    playerNameStr = "Unknown";
                finalResults.append("#");
                finalResults.append(std::to_string(liveBoard[i].Rank));
                finalResults.append(": ");
                finalResults.append(playerNameStr);
                if (i == 0)
                {
                    appendSurvivalSuffix(finalResults);
                }
            }
            return finalResults;
        }

        // Fallback 3: First-place finished player or lobby viewer list
        std::string fallbackWinner = GetFirstPlaceFinishedPlayer();
        if (fallbackWinner.empty())
        {
            bool bGotViewers = false;
            std::string viewers = GetJoinedPlayers(playersWanted, &bGotViewers);
            if (bGotViewers && !viewers.empty() && viewers.find("No ") != 0)
            {
                finalResults = "Participants: " + viewers;
                appendSurvivalSuffix(finalResults);
                return finalResults;
            }
        }
        else
        {
            finalResults = "#1: " + fallbackWinner;
            appendSurvivalSuffix(finalResults);
            return finalResults;
        }

        if (bIsSurvival && piecesSurvived >= 0)
        {
            return "Procedural Survival completed (" + std::to_string(piecesSurvived) +
                (piecesSurvived == 1 ? " piece survived)." : " pieces survived).");
        }

        return "No detailed placement rows were reported by the game.";
    }

    std::vector<RaceResult> ExtractLiveScoreboard(int maxPlayersToFetch)
    {
        std::vector<RaceResult> liveResults;
        if (maxPlayersToFetch <= 0)
            return liveResults;

        SDK::UTopRacePositionsWidgetY2* TopPositionsHUD = GetActiveTopPositionsHUD();
        if (!MemoryHelpers::IsValidLiveUObject(TopPositionsHUD) ||
            !MemoryHelpers::IsValidLiveUObject(TopPositionsHUD->PositionsPanel))
        {
            return liveResults;
        }

        SDK::UClass* entryClass = SDK::UTopRacePositionEntryWidgetY2::StaticClass();
        if (!entryClass)
            return liveResults;

        const int childCount = TopPositionsHUD->PositionsPanel->GetChildrenCount();

        for (int i = 0; i < childCount && static_cast<int>(liveResults.size()) < maxPlayersToFetch; ++i)
        {
            SDK::UWidget* rawChild = TopPositionsHUD->PositionsPanel->GetChildAt(i);
            if (!MemoryHelpers::IsValidLiveUObject(rawChild) || !rawChild->IsA(entryClass))
                continue;

            if (!rawChild->IsVisible())
                continue;

            auto* Entry = static_cast<SDK::UTopRacePositionEntryWidgetY2*>(rawChild);
            const std::string posText = GetWidgetTextUtf8(Entry->PositionTextBlock);
            const std::string rawNameUtf8 = GetWidgetTextUtf8(Entry->PlayerNameTextBlock);

            if (posText.empty() && rawNameUtf8.empty())
                continue;

            RaceResult result;
            result.Rank = ParseRankNumber(posText, static_cast<int>(liveResults.size()) + 1);
            result.bIsValid = true;

            if (!rawNameUtf8.empty())
            {
                std::wstring rawWide = Utf8ToWide(rawNameUtf8);
                std::string cleaned = CleanPlayerNameUtf8(rawWide);
                result.PlayerName = cleaned.empty() ? rawWide : Utf8ToWide(cleaned);
            }

            if (result.PlayerName.empty())
            {
                result.PlayerName = L"Unknown";
            }

            liveResults.push_back(result);
        }

        return liveResults;
    }

    std::string GetFirstPlaceFinishedPlayer()
    {
        SDK::AMarbleRaceGameMode* GameMode = GetMarbleGameMode();
        if (!GameMode || GameMode->PlayersFinished <= 0)
            return "";

        SDK::AMarbleRaceHUDY2* HUD = GetActiveMarbleHUD();
        if (MemoryHelpers::IsValidLiveUObject(HUD) &&
            MemoryHelpers::IsValidLiveUObject(HUD->MarbleRaceWidget) &&
            MemoryHelpers::IsValidLiveUObject(HUD->MarbleRaceWidget->RaceWinnerWidget))
        {
            SDK::URaceWinnerWidgetY2* WinnerWidget = HUD->MarbleRaceWidget->RaceWinnerWidget;
            if (WinnerWidget->Winner.IsValid())
            {
                std::string cleanWinner = CleanPlayerNameUtf8(WinnerWidget->Winner.ToWString());
                if (!cleanWinner.empty())
                    return cleanWinner;
            }

            std::string uiWinner = GetWidgetTextUtf8(WinnerWidget->WinnerNameTextBlock);
            if (!uiWinner.empty())
            {
                std::string cleanWinner = CleanPlayerNameUtf8(Utf8ToWide(uiWinner));
                return cleanWinner.empty() ? uiWinner : cleanWinner;
            }
        }

        SDK::AMarble* FirstPlaceMarble = GameMode->FindMarbleAtPosition(1);
        std::string marbleName = ExtractMarbleNameUtf8(FirstPlaceMarble);
        if (!marbleName.empty())
            return marbleName;

        std::vector<RaceResult> top1 = ExtractLiveScoreboard(1);
        if (!top1.empty() && top1[0].bIsValid)
        {
            std::string boardName = CleanPlayerNameUtf8(top1[0].PlayerName);
            if (!boardName.empty() && boardName != "Unknown")
                return boardName;
        }

        return "";
    }

    bool CollectLiveRaceSnapshot(const std::string& selfCharacterName, LiveRaceSnapshot& outSnapshot)
    {
        outSnapshot = {};

        SDK::AMarbleRaceGameMode* GameMode = GetMarbleGameMode();
        if (!MemoryHelpers::IsValidLiveUObject(GameMode))
            return false;

        SDK::AMarbleRaceGameState* GameState = GetActiveRaceGameState(GameMode);
        SDK::AMarbleRaceHUDY2* HUD = GetActiveMarbleHUD();

        outSnapshot.bValid = true;
        outSnapshot.bRaceFinished = GameMode->bRaceFinished;
        outSnapshot.bWeightModeEnabled = GameMode->bWeightModeEnabled;
        outSnapshot.bIsCommunityMap = GameMode->IsA(SDK::ACustomMapRaceGameMode::StaticClass());

        SDK::UClass* survivalModeClass = SDK::AProceduralSurvivalGameMode::StaticClass();
        if (survivalModeClass && GameMode->IsA(survivalModeClass))
        {
            outSnapshot.bIsSurvivalMode = true;
            SDK::UClass* survivalStateClass = SDK::AProceduralSurvivalGameState::StaticClass();
            if (MemoryHelpers::IsValidLiveUObject(GameState) &&
                survivalStateClass &&
                GameState->IsA(survivalStateClass))
            {
                auto* survivalGS = static_cast<SDK::AProceduralSurvivalGameState*>(GameState);
                outSnapshot.SurvivalPiecesSurvived = (survivalGS->PiecesSurvived > 0) ? survivalGS->PiecesSurvived : 0;
                outSnapshot.SurvivalSurvivorsRemaining = (survivalGS->SurvivorsRemaining > 0) ? survivalGS->SurvivorsRemaining : 0;
            }
        }

        if (GameMode->IsA(SDK::AMarbleLapsRaceGameMode::StaticClass()))
        {
            auto* LapsMode = static_cast<SDK::AMarbleLapsRaceGameMode*>(GameMode);
            outSnapshot.bIsLapsMode = true;
            outSnapshot.RequiredLaps = LapsMode->RequiredLaps;
            outSnapshot.HighestLapCompleted = LapsMode->HighestLapCompleted;
        }

        if (GameState)
        {
            outSnapshot.ElapsedSeconds = GameState->MatchDurationRealTimeSeconds;
        }

        outSnapshot.MapName = ResolveRaceMapName(GameMode, GameState, HUD);
        outSnapshot.TrackRecordSummary = ResolveTrackRecordSummary(GameState, HUD);

        outSnapshot.TotalPlayers = (GameMode->PlayersJoined > 0) ? GameMode->PlayersJoined : 0;
        outSnapshot.FinishedCount = (GameMode->PlayersFinished > 0) ? GameMode->PlayersFinished : 0;
        outSnapshot.EliminatedCount = (GameMode->PlayersEliminated > 0) ? GameMode->PlayersEliminated : 0;
        const int remainingRaw = outSnapshot.TotalPlayers - outSnapshot.FinishedCount - outSnapshot.EliminatedCount;
        outSnapshot.AliveCount = (remainingRaw > 0) ? remainingRaw : 0;
        if (outSnapshot.bIsSurvivalMode && outSnapshot.SurvivalSurvivorsRemaining > outSnapshot.AliveCount)
        {
            outSnapshot.AliveCount = outSnapshot.SurvivalSurvivorsRemaining;
        }

        SDK::UMarbleRaceWidgetY2* RaceWidget =
            (MemoryHelpers::IsValidLiveUObject(HUD) && MemoryHelpers::IsValidLiveUObject(HUD->MarbleRaceWidget))
            ? HUD->MarbleRaceWidget
            : nullptr;

        if (RaceWidget && MemoryHelpers::IsValidLiveUObject(RaceWidget->HeaderWidget))
        {
            SDK::URaceHeaderWidgetY2* Header = RaceWidget->HeaderWidget;
            if (IsWidgetEffectivelyVisible(Header->ForceRaceEndTimerTextBlock))
            {
                std::string timerText = GetWidgetTextUtf8(Header->ForceRaceEndTimerTextBlock);
                if (!timerText.empty() && timerText != "0" && timerText != "0:00" && timerText != "00:00")
                {
                    outSnapshot.bEndTimerActive = true;
                    outSnapshot.EndTimerText = timerText;
                }
            }
        }

        SDK::AFinishLine* FinishActor = GetFinishLineActor(GameMode, GameState);
        SDK::FVector finishPos{};
        const bool bHasFinishPos = MemoryHelpers::IsValidLiveUObject(FinishActor);
        if (bHasFinishPos)
        {
            finishPos = FinishActor->K2_GetActorLocation();
        }

        // Build/refresh the internal track-distance placement list (ranked by track distance left, not in-air distance).
        UpdateInternalPlacementList(&outSnapshot.InternalPlacement, false);

        // Harvest any HUD stat/record text snippets by player name so we preserve them when using internal placement.
        std::unordered_map<std::string, std::pair<std::string, std::string>> hudStatsByLowerName;
        if (RaceWidget &&
            MemoryHelpers::IsValidLiveUObject(RaceWidget->TopPositionsWidget) &&
            MemoryHelpers::IsValidLiveUObject(RaceWidget->TopPositionsWidget->PositionsPanel))
        {
            SDK::UVerticalBox* Panel = RaceWidget->TopPositionsWidget->PositionsPanel;
            SDK::UClass* entryClass = SDK::UTopRacePositionEntryWidgetY2::StaticClass();
            const int childCount = Panel->GetChildrenCount();
            for (int i = 0; i < childCount; ++i)
            {
                SDK::UWidget* rawChild = Panel->GetChildAt(i);
                if (!MemoryHelpers::IsValidLiveUObject(rawChild) || (entryClass && !rawChild->IsA(entryClass)))
                    continue;
                if (!rawChild->IsVisible())
                    continue;
                auto* Entry = static_cast<SDK::UTopRacePositionEntryWidgetY2*>(rawChild);
                const std::string rawName = GetWidgetTextUtf8(Entry->PlayerNameTextBlock);
                if (rawName.empty())
                    continue;
                std::string clean = CleanPlayerNameUtf8(Utf8ToWide(rawName));
                std::string key = clean.empty() ? rawName : clean;
                std::transform(key.begin(), key.end(), key.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                std::string statText;
                std::string recDiff;
                if (MemoryHelpers::IsValidLiveUObject(Entry->StatTextBlock) && Entry->StatTextBlock->IsVisible())
                    statText = GetWidgetTextUtf8(Entry->StatTextBlock);
                if (MemoryHelpers::IsValidLiveUObject(Entry->WorldRecordTimeDifferenceTextBlock) &&
                    Entry->WorldRecordTimeDifferenceTextBlock->IsVisible())
                    recDiff = GetWidgetTextUtf8(Entry->WorldRecordTimeDifferenceTextBlock);
                hudStatsByLowerName[key] = { std::move(statText), std::move(recDiff) };
            }
        }

        constexpr int kMaxTopRacers = 5;
        std::vector<SDK::FVector> racerPositions;
        std::vector<bool> racerHasPosition;

        if (outSnapshot.InternalPlacement.bValid && !outSnapshot.InternalPlacement.Entries.empty())
        {
            const auto& entries = outSnapshot.InternalPlacement.Entries;
            const size_t topCount = (std::min)(entries.size(), static_cast<size_t>(kMaxTopRacers));
            for (size_t i = 0; i < topCount; ++i)
            {
                const TrackPlacementEntry& pe = entries[i];
                LiveRacerInfo info{};
                info.Rank = pe.Rank;
                info.Name = pe.Name;
                info.bIsLapsMarble = pe.bIsLapsMarble;
                info.Lap = pe.Lap;
                info.Checkpoint = pe.Checkpoint;
                info.SpeedMetersPerSec = pe.SpeedMetersPerSec;
                info.DistanceToFinishMeters = pe.TrackDistanceLeftMeters;
                info.DistanceToAheadMeters = pe.GapToAheadMeters;

                std::string lowerKey = pe.Name;
                std::transform(lowerKey.begin(), lowerKey.end(), lowerKey.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                auto hudIt = hudStatsByLowerName.find(lowerKey);
                if (hudIt != hudStatsByLowerName.end())
                {
                    info.StatText = hudIt->second.first;
                    info.RecordDiffText = hudIt->second.second;
                }

                SDK::FVector actorPos{};
                if (MemoryHelpers::IsValidLiveUObject(pe.Marble))
                {
                    info.bHasActor = true;
                    info.Health = pe.Marble->CurrentHealth;
                    info.MaxHealth = pe.Marble->MaxHealth;
                    actorPos = GetMarblePosFast(pe.Marble);
                }

                outSnapshot.TopRacers.push_back(std::move(info));
                racerPositions.push_back(actorPos);
                racerHasPosition.push_back(MemoryHelpers::IsValidLiveUObject(pe.Marble));
            }
        }

        // Fallback to TopPositionsWidget / FindMarbleAtPosition if internal placement has no entries yet.
        if (outSnapshot.TopRacers.empty() &&
            RaceWidget &&
            MemoryHelpers::IsValidLiveUObject(RaceWidget->TopPositionsWidget) &&
            MemoryHelpers::IsValidLiveUObject(RaceWidget->TopPositionsWidget->PositionsPanel))
        {
            SDK::UVerticalBox* Panel = RaceWidget->TopPositionsWidget->PositionsPanel;
            SDK::UClass* entryClass = SDK::UTopRacePositionEntryWidgetY2::StaticClass();
            const int childCount = Panel->GetChildrenCount();

            for (int i = 0; i < childCount && static_cast<int>(outSnapshot.TopRacers.size()) < kMaxTopRacers; ++i)
            {
                SDK::UWidget* rawChild = Panel->GetChildAt(i);
                if (!MemoryHelpers::IsValidLiveUObject(rawChild) || (entryClass && !rawChild->IsA(entryClass)))
                    continue;
                if (!rawChild->IsVisible())
                    continue;

                auto* Entry = static_cast<SDK::UTopRacePositionEntryWidgetY2*>(rawChild);
                const std::string posText = GetWidgetTextUtf8(Entry->PositionTextBlock);
                const std::string rawName = GetWidgetTextUtf8(Entry->PlayerNameTextBlock);
                if (posText.empty() && rawName.empty())
                    continue;

                LiveRacerInfo info{};
                info.Rank = ParseRankNumber(posText, static_cast<int>(outSnapshot.TopRacers.size()) + 1);
                if (!rawName.empty())
                {
                    std::wstring wName = Utf8ToWide(rawName);
                    std::string clean = CleanPlayerNameUtf8(wName);
                    info.Name = clean.empty() ? rawName : clean;
                }
                if (info.Name.empty())
                    continue;

                if (MemoryHelpers::IsValidLiveUObject(Entry->StatTextBlock) && Entry->StatTextBlock->IsVisible())
                {
                    info.StatText = GetWidgetTextUtf8(Entry->StatTextBlock);
                }
                if (MemoryHelpers::IsValidLiveUObject(Entry->WorldRecordTimeDifferenceTextBlock) &&
                    Entry->WorldRecordTimeDifferenceTextBlock->IsVisible())
                {
                    info.RecordDiffText = GetWidgetTextUtf8(Entry->WorldRecordTimeDifferenceTextBlock);
                }

                SDK::AMarble* marble = FindMarbleByNameSafe(GameMode, info.Name);
                if (!marble)
                {
                    marble = GameMode->FindMarbleAtPosition(info.Rank);
                    if (!MemoryHelpers::IsValidLiveUObject(marble))
                        marble = nullptr;
                }

                SDK::FVector actorPos{};
                if (marble)
                {
                    PopulateRacerActorData(marble, finishPos, bHasFinishPos, info, actorPos);
                }

                outSnapshot.TopRacers.push_back(std::move(info));
                racerPositions.push_back(actorPos);
                racerHasPosition.push_back(marble != nullptr);
            }
        }

        // Fallback if TopPositionsWidget isn't populated yet
        if (outSnapshot.TopRacers.empty())
        {
            for (int pos = 1; pos <= kMaxTopRacers; ++pos)
            {
                SDK::AMarble* marble = GameMode->FindMarbleAtPosition(pos);
                if (!MemoryHelpers::IsValidLiveUObject(marble))
                    continue;

                std::string name = ExtractMarbleNameUtf8(marble);
                if (name.empty())
                    continue;

                LiveRacerInfo info{};
                info.Rank = pos;
                info.Name = name;
                SDK::FVector actorPos{};
                PopulateRacerActorData(marble, finishPos, bHasFinishPos, info, actorPos);

                outSnapshot.TopRacers.push_back(std::move(info));
                racerPositions.push_back(actorPos);
                racerHasPosition.push_back(true);
            }
        }

        // Compute gaps between consecutive top racers (prefer track-along distance delta; fall back to 3D only if missing).
        for (size_t i = 1; i < outSnapshot.TopRacers.size(); ++i)
        {
            if (outSnapshot.TopRacers[i].DistanceToAheadMeters >= 0.0f)
                continue;

            if (outSnapshot.TopRacers[i - 1].DistanceToFinishMeters >= 0.0f &&
                outSnapshot.TopRacers[i].DistanceToFinishMeters >= 0.0f)
            {
                outSnapshot.TopRacers[i].DistanceToAheadMeters = (std::max)(
                    0.0f,
                    outSnapshot.TopRacers[i].DistanceToFinishMeters - outSnapshot.TopRacers[i - 1].DistanceToFinishMeters);
            }
            else if (racerHasPosition[i - 1] && racerHasPosition[i])
            {
                const double dx = racerPositions[i - 1].X - racerPositions[i].X;
                const double dy = racerPositions[i - 1].Y - racerPositions[i].Y;
                const double dz = racerPositions[i - 1].Z - racerPositions[i].Z;
                const double distSq = dx * dx + dy * dy + dz * dz;
                if (distSq >= 0.0 && std::isfinite(distSq))
                {
                    outSnapshot.TopRacers[i].DistanceToAheadMeters = static_cast<float>(std::sqrt(distSq) / 100.0);
                }
            }
        }

        if (outSnapshot.TopRacers.size() >= 2 && outSnapshot.TopRacers[1].DistanceToAheadMeters >= 0.0f)
        {
            outSnapshot.LeadGapMeters = outSnapshot.TopRacers[1].DistanceToAheadMeters;
        }
        if (outSnapshot.TopRacers.size() >= 3)
        {
            if (outSnapshot.TopRacers[0].DistanceToFinishMeters >= 0.0f &&
                outSnapshot.TopRacers[2].DistanceToFinishMeters >= 0.0f)
            {
                outSnapshot.Top3SpreadMeters = (std::max)(
                    0.0f,
                    outSnapshot.TopRacers[2].DistanceToFinishMeters - outSnapshot.TopRacers[0].DistanceToFinishMeters);
            }
            else if (racerHasPosition[0] && racerHasPosition[2])
            {
                const double dx = racerPositions[0].X - racerPositions[2].X;
                const double dy = racerPositions[0].Y - racerPositions[2].Y;
                const double dz = racerPositions[0].Z - racerPositions[2].Z;
                const double distSq = dx * dx + dy * dy + dz * dz;
                if (distSq >= 0.0 && std::isfinite(distSq))
                {
                    outSnapshot.Top3SpreadMeters = static_cast<float>(std::sqrt(distSq) / 100.0);
                }
            }
        }

        // Spectated marble info (resolve rank across the full internal placement list, not just top 5!)
        SDK::APlayerController* PC = GetLocalPlayerController();
        if (MemoryHelpers::IsValidLiveUObject(PC))
        {
            SDK::AActor* ViewTarget = PC->GetViewTarget();
            if (MemoryHelpers::IsValidLiveUObject(ViewTarget) &&
                ViewTarget->IsA(SDK::AMarble::StaticClass()))
            {
                auto* specMarble = static_cast<SDK::AMarble*>(ViewTarget);
                outSnapshot.SpectatingName = ExtractMarbleNameUtf8(specMarble);
                if (!outSnapshot.SpectatingName.empty())
                {
                    const SDK::FVector vel = specMarble->GetVelocity();
                    const double speedCmSq = vel.X * vel.X + vel.Y * vel.Y + vel.Z * vel.Z;
                    if (speedCmSq >= 0.0 && std::isfinite(speedCmSq))
                    {
                        outSnapshot.SpectatingSpeedMetersPerSec = static_cast<float>(std::sqrt(speedCmSq) / 100.0);
                    }
                    for (const auto& entry : outSnapshot.InternalPlacement.Entries)
                    {
                        if (entry.Marble == specMarble || EqualsIgnoreCase(entry.Name, outSnapshot.SpectatingName))
                        {
                            outSnapshot.SpectatingRank = entry.Rank;
                            break;
                        }
                    }
                    if (outSnapshot.SpectatingRank == 0)
                    {
                        for (const auto& racer : outSnapshot.TopRacers)
                        {
                            if (EqualsIgnoreCase(racer.Name, outSnapshot.SpectatingName))
                            {
                                outSnapshot.SpectatingRank = racer.Rank;
                                break;
                            }
                        }
                    }
                }
            }
        }

        // Self (Neuro) marble status: check full internal placement list first so rank works at ANY position!
        auto tryResolveSelfName = [&](const std::string& candidate) -> bool
        {
            if (candidate.empty())
                return false;

            for (const auto& entry : outSnapshot.InternalPlacement.Entries)
            {
                if (EqualsIgnoreCase(entry.Name, candidate))
                {
                    outSnapshot.bSelfInRace = true;
                    outSnapshot.bSelfAlive = !entry.bFinished && !entry.bEliminated;
                    outSnapshot.SelfRank = entry.Rank;
                    outSnapshot.SelfLap = entry.Lap;
                    outSnapshot.SelfSpeedMetersPerSec = entry.SpeedMetersPerSec;
                    outSnapshot.SelfDistanceToFinishMeters = entry.TrackDistanceLeftMeters;
                    break;
                }
            }

            if (outSnapshot.SelfRank == 0)
            {
                for (const auto& racer : outSnapshot.TopRacers)
                {
                    if (EqualsIgnoreCase(racer.Name, candidate))
                    {
                        outSnapshot.bSelfInRace = true;
                        outSnapshot.SelfRank = racer.Rank;
                        outSnapshot.SelfLap = racer.Lap;
                        outSnapshot.SelfSpeedMetersPerSec = racer.SpeedMetersPerSec;
                        outSnapshot.SelfDistanceToFinishMeters = racer.DistanceToFinishMeters;
                        break;
                    }
                }
            }

            if (SDK::AMarble* selfMarble = FindMarbleByNameSafe(GameMode, candidate))
            {
                outSnapshot.bSelfInRace = true;
                outSnapshot.bSelfAlive = true;
                LiveRacerInfo selfInfo{};
                SDK::FVector dummyPos{};
                PopulateRacerActorData(selfMarble, finishPos, bHasFinishPos, selfInfo, dummyPos);
                if (selfInfo.Lap > 0)
                    outSnapshot.SelfLap = selfInfo.Lap;
                if (selfInfo.SpeedMetersPerSec >= 0.0f)
                    outSnapshot.SelfSpeedMetersPerSec = selfInfo.SpeedMetersPerSec;
                if (selfInfo.DistanceToFinishMeters >= 0.0f)
                    outSnapshot.SelfDistanceToFinishMeters = selfInfo.DistanceToFinishMeters;
                return true;
            }

            if (!outSnapshot.bSelfInRace && GameState)
            {
                std::wstring wCandidate = Utf8ToWide(candidate);
                if (!wCandidate.empty())
                {
                    SDK::AMOSPlayerState* ps = GameState->FindPlayerStateByName(SDK::FString(wCandidate.c_str()));
                    if (MemoryHelpers::IsValidLiveUObject(ps))
                    {
                        outSnapshot.bSelfInRace = true;
                        return true;
                    }
                }
            }

            return outSnapshot.bSelfInRace;
        };

        if (!tryResolveSelfName(selfCharacterName))
        {
            if (GameState && GameState->IsBroadcasterInGame() &&
                MemoryHelpers::IsValidLiveUObject(PC) &&
                MemoryHelpers::IsValidLiveUObject(PC->PlayerState))
            {
                SDK::FString psName = PC->PlayerState->GetPlayerName();
                std::string localName = CleanPlayerNameUtf8(psName.ToWString());
                tryResolveSelfName(localName);
            }
        }

        // Winner banner info (once at least 1 player finished)
        if (outSnapshot.FinishedCount > 0)
        {
            if (RaceWidget && MemoryHelpers::IsValidLiveUObject(RaceWidget->RaceWinnerWidget))
            {
                SDK::URaceWinnerWidgetY2* WinnerWidget = RaceWidget->RaceWinnerWidget;
                if (WinnerWidget->Winner.IsValid())
                {
                    std::string clean = CleanPlayerNameUtf8(WinnerWidget->Winner.ToWString());
                    if (!clean.empty())
                        outSnapshot.WinnerName = clean;
                }
                if (outSnapshot.WinnerName.empty())
                {
                    std::string uiWinner = GetWidgetTextUtf8(WinnerWidget->WinnerNameTextBlock);
                    if (!uiWinner.empty())
                    {
                        std::string clean = CleanPlayerNameUtf8(Utf8ToWide(uiWinner));
                        outSnapshot.WinnerName = clean.empty() ? uiWinner : clean;
                    }
                }
                outSnapshot.WinnerTimeText = GetWidgetTextUtf8(WinnerWidget->WinningTimeTextBlock);
            }

            if (outSnapshot.WinnerName.empty())
            {
                outSnapshot.WinnerName = GetFirstPlaceFinishedPlayer();
            }
        }

        // Auto-camera story highlight
        if (MemoryHelpers::IsValidLiveUObject(HUD) &&
            MemoryHelpers::IsValidLiveUObject(HUD->AutoCameraStoryWidget) &&
            HUD->AutoCameraStoryWidget->IsVisible() &&
            MemoryHelpers::IsValidLiveUObject(HUD->AutoCameraStoryWidget->StoryDetail) &&
            HUD->AutoCameraStoryWidget->StoryDetail->IsVisible())
        {
            outSnapshot.AutoCameraStory = GetWidgetTextUtf8(HUD->AutoCameraStoryWidget->StoryDetail);
        }

        // Event feed highlights
        if (RaceWidget &&
            MemoryHelpers::IsValidLiveUObject(RaceWidget->EventFeedWidget) &&
            RaceWidget->EventFeedWidget->IsVisible() &&
            MemoryHelpers::IsValidLiveUObject(RaceWidget->EventFeedWidget->EventFeedContainer))
        {
            SDK::UVerticalBox* FeedBox = RaceWidget->EventFeedWidget->EventFeedContainer;
            SDK::UClass* feedTextClass = SDK::UEventFeedTextWidget::StaticClass();
            const int feedCount = FeedBox->GetChildrenCount();
            const int maxFeed = (feedCount < 8) ? feedCount : 8;

            for (int i = 0; i < maxFeed; ++i)
            {
                SDK::UWidget* rawChild = FeedBox->GetChildAt(i);
                if (!MemoryHelpers::IsValidLiveUObject(rawChild) || (feedTextClass && !rawChild->IsA(feedTextClass)))
                    continue;
                if (!rawChild->IsVisible())
                    continue;

                auto* FeedEntry = static_cast<SDK::UEventFeedTextWidget*>(rawChild);
                const std::string lhs = GetWidgetTextUtf8(FeedEntry->EventTextLHS);
                const std::string rhs = GetWidgetTextUtf8(FeedEntry->EventTextRHS);
                std::string combined = lhs;
                if (!lhs.empty() && !rhs.empty())
                    combined += " ";
                combined += rhs;
                combined = TrimAsciiWhitespace(combined);

                if (!combined.empty())
                {
                    outSnapshot.FeedMessages.push_back(std::move(combined));
                }
            }
        }

        return true;
    }
}
