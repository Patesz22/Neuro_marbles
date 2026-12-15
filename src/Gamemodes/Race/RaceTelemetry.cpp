#include "Gamemodes/Race/RaceInternal.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cwchar>
#include <functional>
#include <queue>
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
            float MaxRawSegmentCm = 0.0f;
            float MinRouteZ = 0.0f;
            bool bHasMinRouteZ = false;
            SDK::FVector FallbackFinishPos{ 0.0, 0.0, 0.0 };
            bool bHasFallbackFinishPos = false;
            size_t SourcePieceCount = 0;
            size_t UsedChainPieceCount = 0;
            bool bChainReachedStart = false;
            bool bChainReachedFinish = false;
            std::string BuildMethod;
            bool bHadRouteProvider = false;
            bool bLoggedFallback = false;
            int LastLapsCheckpointCount = 0;
            std::vector<RouteSamplePoint> Points;
            std::chrono::steady_clock::time_point BuiltAt{};
            std::chrono::steady_clock::time_point LastBuildAttempt{};
            CachedUObject<SDK::AMarbleRaceGameMode> BuiltForGameMode;
            std::unordered_map<int32_t, MarbleProgressHint> MarbleHints;
            InternalPlacementSnapshot LastPlacement;
            std::chrono::steady_clock::time_point LastPlacementUpdate{};
            std::chrono::steady_clock::time_point LastRankerLogTime{};
        };

        TrackRouteCache g_TrackRoute;

        struct RouteProviderGetLengthParams
        {
            float ReturnValue = 0.0f;
        };

        struct RouteProviderSampleAtDistanceParams
        {
            float DistanceAlongRoute = 0.0f;
            uint8_t Pad_4[4] = {};
            SDK::FRaceAutoCameraRouteSample OutSample{};
            bool ReturnValue = false;
            uint8_t Pad_71[7] = {};
        };
        static_assert(sizeof(SDK::FRaceAutoCameraRouteSample) == 0x68, "FRaceAutoCameraRouteSample size mismatch");
        static_assert(sizeof(RouteProviderSampleAtDistanceParams) == 0x78, "RouteProviderSampleAtDistanceParams size mismatch");

        struct TrackWorldContext
        {
            SDK::UWorld* World = nullptr;
            SDK::AFinishLine* FinishLineActor = nullptr;
            SDK::FVector StartPos{ 0.0, 0.0, 0.0 };
            bool bHasStartPos = false;
            bool bStartPosIsExplicit = false;
            SDK::FVector FinishPos{ 0.0, 0.0, 0.0 };
            bool bHasFinishPos = false;
            std::vector<SDK::ACheckpoint*> OrderedCheckpoints;
            SDK::FVector FinishCheckpointPos{ 0.0, 0.0, 0.0 };
            bool bHasFinishCheckpointPos = false;
            std::vector<SDK::FVector> ActiveMarblePositions;
            size_t MapPieceCount = 0;
            size_t MBPieceCount = 0;
            size_t MapTileCount = 0;
            size_t SplineActorCount = 0;
        };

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

        bool IsNonZeroFiniteVec(const SDK::FVector& v)
        {
            return IsFiniteVec(v) && (std::abs(v.X) > 1e-3 || std::abs(v.Y) > 1e-3 || std::abs(v.Z) > 1e-3);
        }

        bool IsLiveNonArchetypeObject(const SDK::UObject* obj)
        {
            if (!MemoryHelpers::IsValidLiveUObject(obj))
                return false;

            const uint32_t flags = static_cast<uint32_t>(obj->Flags);
            if ((flags & static_cast<uint32_t>(SDK::EObjectFlags::ArchetypeObject)) != 0)
                return false;

            return true;
        }

        bool IsActorInWorld(const SDK::AActor* actor, SDK::UWorld* world)
        {
            if (!IsLiveNonArchetypeObject(actor) || actor->IsActorBeingDestroyed())
                return false;

            if (!world)
                return true;

            SDK::UClass* levelClass = SDK::ULevel::StaticClass();
            const SDK::UObject* outer = actor->Outer;
            for (int depth = 0; depth < 6 && MemoryHelpers::IsValidLiveUObject(outer); ++depth)
            {
                if (outer == world)
                    return true;
                if (levelClass && outer->IsA(levelClass))
                {
                    auto* lvl = static_cast<const SDK::ULevel*>(outer);
                    return lvl->OwningWorld == world;
                }
                outer = outer->Outer;
            }
            return false;
        }

        template <typename Fn>
        void ForEachLiveWorldActor(SDK::UWorld* world, Fn&& fn)
        {
            bool bIteratedLevels = false;
            if (MemoryHelpers::IsValidLiveUObject(world))
            {
                const int levelCount = world->Levels.Num();
                if (levelCount > 0 && levelCount < 256)
                {
                    SDK::UClass* actorClass = SDK::AActor::StaticClass();
                    for (int li = 0; li < levelCount; ++li)
                    {
                        SDK::ULevel* level = world->Levels[li];
                        if (!MemoryHelpers::IsValidLiveUObject(level))
                            continue;

                        const int actorCount = level->Actors.Num();
                        if (actorCount <= 0 || actorCount > 100000)
                            continue;

                        bIteratedLevels = true;
                        for (int ai = 0; ai < actorCount; ++ai)
                        {
                            SDK::AActor* actor = level->Actors[ai];
                            if (!IsLiveNonArchetypeObject(actor))
                                continue;
                            if (actorClass && !actor->IsA(actorClass))
                                continue;
                            if (actor->IsActorBeingDestroyed())
                                continue;
                            fn(actor);
                        }
                    }
                }
            }

            if (bIteratedLevels || !SDK::UObject::GObjects)
                return;

            SDK::UClass* actorClass = SDK::AActor::StaticClass();
            if (!actorClass)
                return;

            const int objCount = SDK::UObject::GObjects->Num();
            for (int i = objCount - 1; i >= 0; --i)
            {
                if (i >= SDK::UObject::GObjects->Num())
                    break;
                SDK::UObject* obj = SDK::UObject::GObjects->GetByIndex(i);
                if (!IsLiveNonArchetypeObject(obj) || !obj->IsA(actorClass))
                    continue;
                auto* actor = static_cast<SDK::AActor*>(obj);
                if (!IsActorInWorld(actor, world))
                    continue;
                fn(actor);
            }
        }

        SDK::FVector GetMarblePosFast(SDK::AMarble* marble)
        {
            if (MemoryHelpers::IsValidLiveUObject(marble->PrimitiveRootComponent))
                return marble->PrimitiveRootComponent->K2_GetComponentLocation();
            if (MemoryHelpers::IsValidLiveUObject(marble->_MarbleMesh))
                return marble->_MarbleMesh->K2_GetComponentLocation();
            return marble->K2_GetActorLocation();
        }

        SDK::FVector GetMarbleVelFast(SDK::AMarble* marble)
        {
            if (MemoryHelpers::IsValidLiveUObject(marble->PrimitiveRootComponent))
            {
                const SDK::FVector v = marble->PrimitiveRootComponent->GetComponentVelocity();
                if (IsFiniteVec(v) && (v.X * v.X + v.Y * v.Y + v.Z * v.Z) > 1.0)
                    return v;
            }
            if (MemoryHelpers::IsValidLiveUObject(marble->_MarbleMesh))
            {
                const SDK::FVector v = marble->_MarbleMesh->GetComponentVelocity();
                if (IsFiniteVec(v) && (v.X * v.X + v.Y * v.Y + v.Z * v.Z) > 1.0)
                    return v;
            }
            return marble->GetVelocity();
        }

        SDK::UFunction* FindFunctionInHierarchy(const SDK::UClass* cls, const char* funcName)
        {
            if (!cls || !funcName)
                return nullptr;

            for (const SDK::UStruct* cur = cls; MemoryHelpers::IsValidLiveUObject(cur); cur = cur->SuperStruct)
            {
                for (SDK::UField* field = cur->Children; MemoryHelpers::IsValidLiveUObject(field); field = field->Next)
                {
                    if (field->HasTypeFlag(SDK::EClassCastFlags::Function) && field->GetName() == funcName)
                        return static_cast<SDK::UFunction*>(field);
                }
            }
            return nullptr;
        }

        SDK::UFunction* FindRouteProviderFunction(SDK::UObject* providerObj, const char* funcName)
        {
            if (!IsLiveNonArchetypeObject(providerObj) || !providerObj->Class)
                return nullptr;

            if (SDK::UFunction* fn = FindFunctionInHierarchy(providerObj->Class, funcName))
                return fn;

            SDK::UClass* ifaceClass = SDK::IRaceAutoCameraRouteProvider::StaticClass();
            if (MemoryHelpers::IsValidLiveUObject(ifaceClass))
            {
                if (SDK::UFunction* fn = FindFunctionInHierarchy(ifaceClass, funcName))
                    return fn;
            }
            return nullptr;
        }

        bool InvokeRouteProviderGetLength(SDK::UObject* providerObj, float& outLength)
        {
            outLength = 0.0f;
            SDK::UFunction* func = FindRouteProviderFunction(providerObj, "GetRouteLength");
            if (!func)
                return false;

            RouteProviderGetLengthParams parms{};
            const auto origFlags = func->FunctionFlags;
            func->FunctionFlags |= 0x400;
            providerObj->ProcessEvent(func, &parms);
            func->FunctionFlags = origFlags;

            if (!std::isfinite(parms.ReturnValue) || parms.ReturnValue < 150.0f || parms.ReturnValue > 5000000.0f)
                return false;

            outLength = parms.ReturnValue;
            return true;
        }

        bool InvokeRouteProviderSampleAtDistance(
            SDK::UObject* providerObj,
            float distanceCm,
            SDK::FRaceAutoCameraRouteSample& outSample)
        {
            outSample = {};
            SDK::UFunction* func = FindRouteProviderFunction(providerObj, "SampleRouteAtDistance");
            if (!func)
                return false;

            RouteProviderSampleAtDistanceParams parms{};
            parms.DistanceAlongRoute = distanceCm;
            const auto origFlags = func->FunctionFlags;
            func->FunctionFlags |= 0x400;
            providerObj->ProcessEvent(func, &parms);
            func->FunctionFlags = origFlags;

            if (!parms.ReturnValue || !parms.OutSample.bValid || !IsFiniteVec(parms.OutSample.Location))
                return false;

            outSample = parms.OutSample;
            return true;
        }

        bool ContainsInsensitive(const std::string& haystack, const char* needle)
        {
            if (!needle || !*needle || haystack.empty())
                return false;

            std::string lowerH = haystack;
            std::transform(lowerH.begin(), lowerH.end(), lowerH.begin(),
                [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            std::string lowerN(needle);
            std::transform(lowerN.begin(), lowerN.end(), lowerN.begin(),
                [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            return lowerH.find(lowerN) != std::string::npos;
        }

        bool IsLikelyDecorativeSplineOwner(SDK::AActor* owner)
        {
            if (!MemoryHelpers::IsValidLiveUObject(owner))
                return true;

            SDK::UClass* splineActorClass = SDK::ASplineActor::StaticClass();
            SDK::UClass* tiltedSplineClass = SDK::ATiltedSplineActor::StaticClass();
            if ((splineActorClass && owner->IsA(splineActorClass)) ||
                (tiltedSplineClass && owner->IsA(tiltedSplineClass)))
            {
                return false;
            }

            const std::string clsName = owner->Class ? owner->Class->GetName() : "";
            const std::string objName = owner->GetName();

            static constexpr const char* kRejectTokens[] = {
                "cinecamera", "camerarig", "rigrail", "water", "river", "ocean", "lake",
                "stream", "cloud", "sky", "bird", "fish", "whale", "boat", "ship", "train",
                "cable", "wire", "rope", "fence", "wall", "foliage", "tree", "vine",
                "light", "lantern", "banner", "flag", "decor", "ambient", "fx", "vfx", "niagara",
                "particle", "audio", "sound", "crowd", "spectator"
            };

            for (const char* tok : kRejectTokens)
            {
                if (ContainsInsensitive(clsName, tok) || ContainsInsensitive(objName, tok))
                    return true;
            }
            return false;
        }

        void AppendPieceWaypointsClean(
            std::vector<SDK::FVector>& outPts,
            const SDK::FVector& entry,
            bool bHasEntry,
            const SDK::FVector& center,
            bool bHasCenter,
            const SDK::FVector& exit,
            bool bHasExit)
        {
            if (bHasEntry)
                outPts.push_back(entry);

            if (bHasCenter)
            {
                bool bIncludeCenter = (!bHasEntry || !bHasExit);
                if (bHasEntry && bHasExit)
                {
                    const double abX = exit.X - entry.X;
                    const double abY = exit.Y - entry.Y;
                    const double abZ = exit.Z - entry.Z;
                    const double abLenSq = abX * abX + abY * abY + abZ * abZ;
                    if (abLenSq > 2500.0)
                    {
                        const double t = ((center.X - entry.X) * abX +
                                          (center.Y - entry.Y) * abY +
                                          (center.Z - entry.Z) * abZ) / abLenSq;
                        // Only insert piece pivot when it lies cleanly between entry and exit (avoids backtracking zigzags).
                        if (t > 0.15 && t < 0.85)
                        {
                            const SDK::FVector proj{
                                entry.X + abX * t,
                                entry.Y + abY * t,
                                entry.Z + abZ * t
                            };
                            const double offsetSq = DistSq3D(center, proj);
                            if (offsetSq > 400.0 && offsetSq < abLenSq * 0.60)
                                bIncludeCenter = true;
                        }
                    }
                }
                if (bIncludeCenter)
                    outPts.push_back(center);
            }

            if (bHasExit)
                outPts.push_back(exit);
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
            double& outPerpDistSq,
            SDK::FVector* outClosestPoint = nullptr)
        {
            if (pts.size() < 2 || !IsFiniteVec(worldPos))
                return false;

            bool bFound = false;
            double bestDistSq = 1e30;
            float bestAlong = 0.0f;
            SDK::FVector bestProj{ 0.0, 0.0, 0.0 };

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
                    bestProj = proj;
                    bFound = true;
                }
            }

            if (bFound)
            {
                outAlongDistCm = bestAlong;
                outPerpDistSq = bestDistSq;
                if (outClosestPoint)
                    *outClosestPoint = bestProj;
            }
            return bFound;
        }

        void FinalizeRoutePolyline(
            std::vector<SDK::FVector>& rawPoints,
            ETrackRouteSource source,
            bool bIsClosedLoop,
            const TrackWorldContext& ctx,
            size_t sourcePieceCount = 0,
            const char* buildMethod = "Direct",
            size_t usedChainPieces = 0,
            bool bReachedStart = true,
            bool bReachedFinish = true)
        {
            if (rawPoints.size() < 2)
                return;

            // 1. Deduplicate near-identical consecutive points & drop non-finite coordinates.
            std::vector<SDK::FVector> cleaned;
            cleaned.reserve(rawPoints.size() + 2);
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

            auto buildTempSamples = [](const std::vector<SDK::FVector>& pts) -> std::vector<RouteSamplePoint>
            {
                std::vector<RouteSamplePoint> tmp;
                tmp.reserve(pts.size());
                float d = 0.0f;
                tmp.push_back(RouteSamplePoint{ pts[0], 0.0f });
                for (size_t i = 1; i < pts.size(); ++i)
                {
                    const double seg = std::sqrt(DistSq3D(pts[i - 1], pts[i]));
                    if (!std::isfinite(seg) || seg < 1.0)
                        continue;
                    d += static_cast<float>(seg);
                    tmp.push_back(RouteSamplePoint{ pts[i], d });
                }
                return tmp;
            };

            if (bIsClosedLoop)
            {
                // Strip duplicate closing vertex while manipulating cyclic order.
                if (cleaned.size() >= 3 && DistSq3D(cleaned.front(), cleaned.back()) < 2500.0)
                {
                    cleaned.pop_back();
                }
                if (cleaned.size() < 3)
                    return;

                // 2a. Orient closed loop forward along ordered checkpoints (CP0 -> CP1 -> CP2 ...).
                if (ctx.OrderedCheckpoints.size() >= 2)
                {
                    std::vector<SDK::FVector> closedTmp = cleaned;
                    closedTmp.push_back(cleaned.front());
                    std::vector<RouteSamplePoint> tmpSamples = buildTempSamples(closedTmp);
                    const float loopLen = tmpSamples.empty() ? 0.0f : tmpSamples.back().CumDistCm;

                    if (loopLen > 100.0f)
                    {
                        std::vector<float> cpAlong;
                        cpAlong.reserve(ctx.OrderedCheckpoints.size());
                        for (SDK::ACheckpoint* cp : ctx.OrderedCheckpoints)
                        {
                            if (!MemoryHelpers::IsValidLiveUObject(cp))
                                continue;
                            const SDK::FVector cpLoc = cp->K2_GetActorLocation();
                            if (!IsFiniteVec(cpLoc))
                                continue;
                            float along = 0.0f;
                            double pSq = 1e30;
                            if (ProjectPointOntoPolyline(tmpSamples, cpLoc, false, 0.0f, loopLen, along, pSq))
                                cpAlong.push_back(along);
                        }

                        if (cpAlong.size() >= 2)
                        {
                            double signedForwardSum = 0.0;
                            for (size_t i = 0; i + 1 < cpAlong.size(); ++i)
                            {
                                double delta = static_cast<double>(cpAlong[i + 1] - cpAlong[i]);
                                while (delta > loopLen * 0.5)
                                    delta -= loopLen;
                                while (delta <= -loopLen * 0.5)
                                    delta += loopLen;
                                signedForwardSum += delta;
                            }
                            if (signedForwardSum < -50.0)
                            {
                                std::reverse(cleaned.begin(), cleaned.end());
                            }
                        }
                    }
                }

                // 2b. Rotate loop so index 0 sits at the Start/Finish line so alongCm=0..TotalLengthCm matches a full lap.
                SDK::FVector anchorPos{};
                bool bHasAnchor = false;
                if (ctx.bHasFinishCheckpointPos)
                {
                    anchorPos = ctx.FinishCheckpointPos;
                    bHasAnchor = true;
                }
                else if (ctx.bHasFinishPos)
                {
                    anchorPos = ctx.FinishPos;
                    bHasAnchor = true;
                }
                else if (ctx.bHasStartPos)
                {
                    anchorPos = ctx.StartPos;
                    bHasAnchor = true;
                }

                if (bHasAnchor)
                {
                    size_t bestIdx = 0;
                    double bestSq = 1e30;
                    for (size_t i = 0; i < cleaned.size(); ++i)
                    {
                        const double dSq = DistSq3D(cleaned[i], anchorPos);
                        if (dSq < bestSq)
                        {
                            bestSq = dSq;
                            bestIdx = i;
                        }
                    }
                    if (bestIdx > 0 && bestSq <= (6000.0 * 6000.0))
                    {
                        std::rotate(cleaned.begin(), cleaned.begin() + static_cast<ptrdiff_t>(bestIdx), cleaned.end());
                    }
                }

                // Re-close loop cleanly back to start/finish.
                cleaned.push_back(cleaned.front());
            }
            else
            {
                // 2c. Ensure non-loop polyline is oriented Start -> Finish (not Finish -> Start).
                bool bShouldReverse = false;
                if (ctx.bHasFinishPos)
                {
                    const double frontToFinish = DistSq3D(cleaned.front(), ctx.FinishPos);
                    const double backToFinish = DistSq3D(cleaned.back(), ctx.FinishPos);
                    bShouldReverse = (frontToFinish < backToFinish);
                    if (ctx.bHasStartPos)
                    {
                        const double forwardScore = DistSq3D(cleaned.front(), ctx.StartPos) + backToFinish;
                        const double reverseScore = DistSq3D(cleaned.back(), ctx.StartPos) + frontToFinish;
                        bShouldReverse = (reverseScore < forwardScore);
                    }
                }
                else if (ctx.bHasStartPos)
                {
                    bShouldReverse = (DistSq3D(cleaned.back(), ctx.StartPos) < DistSq3D(cleaned.front(), ctx.StartPos));
                }
                else if (cleaned.front().Z + 200.0 < cleaned.back().Z)
                {
                    // Last-resort tiebreaker: marbles race downhill.
                    bShouldReverse = true;
                }

                if (bShouldReverse)
                {
                    std::reverse(cleaned.begin(), cleaned.end());
                }

                // If finishPos lies beyond the final route point (spline/pieces stopped short of finish cup), extend to finishPos.
                if (ctx.bHasFinishPos)
                {
                    const double endToFinSq = DistSq3D(cleaned.back(), ctx.FinishPos);
                    if (endToFinSq > (200.0 * 200.0) && endToFinSq < (15000.0 * 15000.0))
                    {
                        std::vector<RouteSamplePoint> tmpSamples = buildTempSamples(cleaned);
                        const float tmpLen = tmpSamples.empty() ? 0.0f : tmpSamples.back().CumDistCm;
                        float projFin = 0.0f;
                        double projPerpSq = 1e30;
                        const bool bAlreadyCoversFinish =
                            tmpLen > 100.0f &&
                            ProjectPointOntoPolyline(tmpSamples, ctx.FinishPos, false, 0.0f, tmpLen, projFin, projPerpSq) &&
                            projFin >= tmpLen * 0.55f &&
                            projPerpSq <= (1000.0 * 1000.0);

                        if (!bAlreadyCoversFinish)
                        {
                            cleaned.push_back(ctx.FinishPos);
                        }
                    }
                }
            }

            // 3. Subdivide long segments smoothly so windowed projection stays accurate around curves & drops.
            double totalRawLen = 0.0;
            double maxRawSeg = 0.0;
            for (size_t i = 1; i < cleaned.size(); ++i)
            {
                const double segLen = std::sqrt(DistSq3D(cleaned[i - 1], cleaned[i]));
                if (std::isfinite(segLen) && segLen >= 1.0)
                {
                    totalRawLen += segLen;
                    if (segLen > maxRawSeg)
                        maxRawSeg = segLen;
                }
            }

            const double targetStepCm = (std::max)(200.0, totalRawLen / 1200.0);
            std::vector<RouteSamplePoint> samples;
            samples.reserve((std::min)(static_cast<size_t>(1800), cleaned.size() * 4));
            float cumDist = 0.0f;
            samples.push_back(RouteSamplePoint{ cleaned[0], 0.0f });
            for (size_t i = 1; i < cleaned.size(); ++i)
            {
                const SDK::FVector& prev = cleaned[i - 1];
                const SDK::FVector& curr = cleaned[i];
                const double segLen = std::sqrt(DistSq3D(prev, curr));
                if (!std::isfinite(segLen) || segLen < 1.0)
                    continue;

                const int subSteps = std::clamp(static_cast<int>(std::ceil(segLen / targetStepCm)), 1, 200);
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
            if (!bIsClosedLoop && ctx.bHasFinishPos)
            {
                float projFinish = cumDist;
                double perpSq = 1e30;
                if (ProjectPointOntoPolyline(samples, ctx.FinishPos, false, 0.0f, cumDist, projFinish, perpSq) &&
                    projFinish >= cumDist * 0.55f &&
                    perpSq <= (2500.0 * 2500.0))
                {
                    finishDistCm = projFinish;
                }
            }

            double minZ = samples[0].Pos.Z;
            for (const auto& sp : samples)
            {
                if (sp.Pos.Z < minZ)
                    minZ = sp.Pos.Z;
            }
            if (ctx.bHasFinishPos && ctx.FinishPos.Z < minZ)
            {
                minZ = ctx.FinishPos.Z;
            }

            g_TrackRoute.Points = std::move(samples);
            g_TrackRoute.Source = source;
            g_TrackRoute.bIsClosedLoop = bIsClosedLoop;
            g_TrackRoute.TotalLengthCm = cumDist;
            g_TrackRoute.FinishDistCm = (finishDistCm > 50.0f) ? finishDistCm : cumDist;
            g_TrackRoute.MaxRawSegmentCm = static_cast<float>(maxRawSeg);
            g_TrackRoute.MinRouteZ = static_cast<float>(minZ);
            g_TrackRoute.bHasMinRouteZ = std::isfinite(minZ);
            g_TrackRoute.SourcePieceCount = sourcePieceCount;
            g_TrackRoute.UsedChainPieceCount = usedChainPieces;
            g_TrackRoute.bChainReachedStart = bReachedStart;
            g_TrackRoute.bChainReachedFinish = bReachedFinish;
            g_TrackRoute.BuildMethod = buildMethod ? buildMethod : "Direct";
            g_TrackRoute.bInitialized = true;
            g_TrackRoute.bLoggedFallback = false;
            g_TrackRoute.BuiltAt = std::chrono::steady_clock::now();
        }

        SDK::UObject* FindActiveRouteProviderObject(
            SDK::AMarbleRaceGameMode* gameMode,
            SDK::AMarbleRaceGameState* gameState,
            SDK::UWorld* world)
        {
            if (IsLiveNonArchetypeObject(gameState) &&
                gameState->IsA(SDK::ALapsGameState::StaticClass()))
            {
                return gameState;
            }

            if (IsLiveNonArchetypeObject(gameMode) &&
                gameMode->IsA(SDK::ATiltedGameMode::StaticClass()))
            {
                auto* tiltedGM = static_cast<SDK::ATiltedGameMode*>(gameMode);
                if (IsLiveNonArchetypeObject(tiltedGM->TiltedSplineActor) &&
                    !tiltedGM->TiltedSplineActor->IsActorBeingDestroyed())
                {
                    return tiltedGM->TiltedSplineActor;
                }
            }

            SDK::APlayerController* pc = GetLocalPlayerController();
            SDK::UClass* mosPcClass = SDK::AMOSPlayerController::StaticClass();
            if (MemoryHelpers::IsValidLiveUObject(pc) && mosPcClass && pc->IsA(mosPcClass))
            {
                auto* mosPc = static_cast<SDK::AMOSPlayerController*>(pc);
                if (MemoryHelpers::IsValidLiveUObject(mosPc->ProceduralRaceCameraDirector))
                {
                    SDK::UObject* rpObj = mosPc->ProceduralRaceCameraDirector->RouteProvider.GetObjectRef();
                    if (IsLiveNonArchetypeObject(rpObj) &&
                        FindRouteProviderFunction(rpObj, "GetRouteLength") != nullptr &&
                        FindRouteProviderFunction(rpObj, "SampleRouteAtDistance") != nullptr)
                    {
                        return rpObj;
                    }
                }
            }

            SDK::ATiltedSplineActor* foundTilted = nullptr;
            SDK::UClass* tiltedSplineClass = SDK::ATiltedSplineActor::StaticClass();
            if (tiltedSplineClass)
            {
                ForEachLiveWorldActor(world, [&](SDK::AActor* actor)
                {
                    if (!foundTilted && actor->IsA(tiltedSplineClass))
                        foundTilted = static_cast<SDK::ATiltedSplineActor*>(actor);
                });
            }
            return foundTilted;
        }

        bool TryBuildFromRouteProvider(
            SDK::AMarbleRaceGameMode* gameMode,
            SDK::AMarbleRaceGameState* gameState,
            bool bIsLapsMode,
            const TrackWorldContext& ctx)
        {
            SDK::UObject* providerObj = FindActiveRouteProviderObject(gameMode, gameState, ctx.World);
            if (!providerObj)
                return false;

            float routeLen = 0.0f;
            if (!InvokeRouteProviderGetLength(providerObj, routeLen))
                return false;

            const int numSamples = std::clamp(static_cast<int>(std::ceil(routeLen / 150.0f)), 48, 1200);
            std::vector<SDK::FVector> rawPts;
            rawPts.reserve(static_cast<size_t>(numSamples) + 1);
            for (int i = 0; i <= numSamples; ++i)
            {
                const float dist = (routeLen * static_cast<float>(i)) / static_cast<float>(numSamples);
                SDK::FRaceAutoCameraRouteSample sample{};
                if (InvokeRouteProviderSampleAtDistance(providerObj, dist, sample))
                {
                    rawPts.push_back(sample.Location);
                }
            }

            if (rawPts.size() < 4)
                return false;

            bool bClosedLoop = bIsLapsMode;
            if (!bClosedLoop && rawPts.size() >= 8 &&
                DistSq3D(rawPts.front(), rawPts.back()) < (400.0 * 400.0) &&
                !ctx.bHasFinishPos)
            {
                bClosedLoop = true;
            }

            g_TrackRoute.bHadRouteProvider = true;
            FinalizeRoutePolyline(rawPts, ETrackRouteSource::RouteProvider, bClosedLoop, ctx);
            return g_TrackRoute.bInitialized;
        }

        bool TryBuildFromSplineActor(
            SDK::AMarbleRaceGameMode* gameMode,
            SDK::AMarbleRaceGameState* gameState,
            bool bIsLapsMode,
            const TrackWorldContext& ctx)
        {
            struct SplineCandidate
            {
                SDK::USplineComponent* Spline = nullptr;
                int Priority = 0; // 3 = explicit track ref, 2 = ASplineActor/ATiltedSplineActor, 1 = generic world USplineComponent
                float LengthCm = 0.0f;
                bool bClosedLoop = false;
                double Score = -1e30;
            };

            std::vector<SplineCandidate> candidates;
            std::unordered_set<SDK::USplineComponent*> seenSplines;

            auto addCandidate = [&](SDK::USplineComponent* spline, int priority)
            {
                if (!IsLiveNonArchetypeObject(spline))
                    return;
                if (seenSplines.find(spline) != seenSplines.end())
                    return;

                const int numPts = spline->GetNumberOfSplinePoints();
                if (numPts < 2)
                    return;

                const float len = spline->GetSplineLength();
                if (!std::isfinite(len) || len < 150.0f || len > 5000000.0f)
                    return;

                seenSplines.insert(spline);
                SplineCandidate cand{};
                cand.Spline = spline;
                cand.Priority = priority;
                cand.LengthCm = len;
                cand.bClosedLoop = spline->IsClosedLoop();
                candidates.push_back(cand);
            };

            // Priority 3: Explicit known track spline references.
            if (IsLiveNonArchetypeObject(gameState) &&
                gameState->IsA(SDK::ALapsGameState::StaticClass()))
            {
                auto* lapsGS = static_cast<SDK::ALapsGameState*>(gameState);
                if (IsLiveNonArchetypeObject(lapsGS->RacePositionSplineActor) &&
                    !lapsGS->RacePositionSplineActor->IsActorBeingDestroyed())
                {
                    addCandidate(lapsGS->RacePositionSplineActor->SplineComponent, 3);
                }
            }

            if (IsLiveNonArchetypeObject(gameMode) &&
                gameMode->IsA(SDK::ATiltedGameMode::StaticClass()))
            {
                auto* tiltedGM = static_cast<SDK::ATiltedGameMode*>(gameMode);
                if (IsLiveNonArchetypeObject(tiltedGM->TiltedSplineActor) &&
                    !tiltedGM->TiltedSplineActor->IsActorBeingDestroyed())
                {
                    addCandidate(tiltedGM->TiltedSplineActor->LevelPathSplineComponent, 3);
                }
            }

            SDK::UClass* followCamClass = SDK::AFollowCamera::StaticClass();
            SDK::UClass* splineActorClass = SDK::ASplineActor::StaticClass();
            SDK::UClass* tiltedSplineClass = SDK::ATiltedSplineActor::StaticClass();

            ForEachLiveWorldActor(ctx.World, [&](SDK::AActor* actor)
            {
                if (followCamClass && actor->IsA(followCamClass))
                {
                    auto* cam = static_cast<SDK::AFollowCamera*>(actor);
                    if (IsLiveNonArchetypeObject(cam->Spline) && !cam->Spline->IsActorBeingDestroyed())
                    {
                        addCandidate(cam->Spline->SplineComponent, 3);
                    }
                }
                if (splineActorClass && actor->IsA(splineActorClass))
                {
                    auto* sa = static_cast<SDK::ASplineActor*>(actor);
                    addCandidate(sa->SplineComponent, 2);
                }
                if (tiltedSplineClass && actor->IsA(tiltedSplineClass))
                {
                    auto* tsa = static_cast<SDK::ATiltedSplineActor*>(actor);
                    addCandidate(tsa->LevelPathSplineComponent, 2);
                }
            });

            // Priority 1: Scan live USplineComponents belonging to actors in the current world (handles BP track splines!).
            if (SDK::UObject::GObjects)
            {
                SDK::UClass* splineCompClass = SDK::USplineComponent::StaticClass();
                if (splineCompClass)
                {
                    const int objCount = SDK::UObject::GObjects->Num();
                    for (int i = objCount - 1; i >= 0; --i)
                    {
                        if (i >= SDK::UObject::GObjects->Num())
                            break;
                        SDK::UObject* obj = SDK::UObject::GObjects->GetByIndex(i);
                        if (!IsLiveNonArchetypeObject(obj) || !obj->IsA(splineCompClass))
                            continue;

                        auto* splineComp = static_cast<SDK::USplineComponent*>(obj);
                        if (seenSplines.find(splineComp) != seenSplines.end())
                            continue;

                        SDK::AActor* owner = splineComp->GetOwner();
                        if (!IsActorInWorld(owner, ctx.World))
                            continue;
                        if (IsLikelyDecorativeSplineOwner(owner))
                            continue;

                        addCandidate(splineComp, 1);
                    }
                }
            }

            if (candidates.empty())
                return false;

            // Validate and score every candidate spline against start/finish/active marble positions so
            // decorative sky/river/camera-rail splines are never mistaken for the race track!
            SplineCandidate* bestCand = nullptr;
            for (auto& cand : candidates)
            {
                constexpr int kProbeSamples = 40;
                std::vector<SDK::FVector> probePts;
                probePts.reserve(kProbeSamples + 1);
                SDK::FVector minB{ 1e18, 1e18, 1e18 };
                SDK::FVector maxB{ -1e18, -1e18, -1e18 };
                for (int i = 0; i <= kProbeSamples; ++i)
                {
                    const float d = (cand.LengthCm * static_cast<float>(i)) / static_cast<float>(kProbeSamples);
                    const SDK::FVector p = cand.Spline->GetLocationAtDistanceAlongSpline(d, SDK::ESplineCoordinateSpace::World);
                    if (!IsFiniteVec(p))
                        continue;
                    probePts.push_back(p);
                    minB.X = (std::min)(minB.X, p.X);
                    minB.Y = (std::min)(minB.Y, p.Y);
                    minB.Z = (std::min)(minB.Z, p.Z);
                    maxB.X = (std::max)(maxB.X, p.X);
                    maxB.Y = (std::max)(maxB.Y, p.Y);
                    maxB.Z = (std::max)(maxB.Z, p.Z);
                }

                if (probePts.size() < 4)
                    continue;

                const double extentSq = DistSq3D(minB, maxB);
                if (extentSq < (150.0 * 150.0))
                    continue;

                auto minDistCmToPts = [&](const SDK::FVector& target) -> double
                {
                    double bestSq = 1e30;
                    for (const auto& p : probePts)
                    {
                        const double dSq = DistSq3D(p, target);
                        if (dSq < bestSq)
                            bestSq = dSq;
                    }
                    return std::sqrt(bestSq);
                };

                double score = static_cast<double>(cand.Priority) * 100000.0;

                if (ctx.bHasFinishPos)
                {
                    const double finDist = minDistCmToPts(ctx.FinishPos);
                    if (cand.Priority < 3 && finDist > 8500.0)
                        continue;
                    score -= finDist * 8.0;
                    // Extra bonus when an endpoint sits near the finish line (non-loop).
                    if (!cand.bClosedLoop && !bIsLapsMode)
                    {
                        const double endFinDist = (std::min)(
                            std::sqrt(DistSq3D(probePts.front(), ctx.FinishPos)),
                            std::sqrt(DistSq3D(probePts.back(), ctx.FinishPos)));
                        if (endFinDist < 3500.0)
                            score += (3500.0 - endFinDist) * 4.0;
                    }
                }

                if (ctx.bHasStartPos)
                {
                    const double startDist = minDistCmToPts(ctx.StartPos);
                    if (cand.Priority == 1 && !ctx.bHasFinishPos && startDist > 8500.0)
                        continue;
                    score -= startDist * 4.0;
                }

                if (!ctx.ActiveMarblePositions.empty())
                {
                    int nearMarbleCount = 0;
                    double avgMarbleDist = 0.0;
                    for (const auto& mp : ctx.ActiveMarblePositions)
                    {
                        const double md = minDistCmToPts(mp);
                        avgMarbleDist += md;
                        if (md <= 6500.0)
                            nearMarbleCount++;
                    }
                    avgMarbleDist /= static_cast<double>(ctx.ActiveMarblePositions.size());
                    const double nearRatio = static_cast<double>(nearMarbleCount) /
                        static_cast<double>(ctx.ActiveMarblePositions.size());
                    if (cand.Priority < 3 && nearRatio < 0.45 && avgMarbleDist > 9000.0)
                        continue;
                    score -= avgMarbleDist * 5.0;
                    score += nearRatio * 20000.0;
                }
                else if (cand.Priority == 1 && !ctx.bHasFinishPos && !ctx.bHasStartPos)
                {
                    // Without any anchors yet, don't blindly lock onto an unknown generic USplineComponent.
                    continue;
                }

                // Prefer longer track splines among validated candidates (capped so decor length never overrides fit).
                score += (std::min)(static_cast<double>(cand.LengthCm), 500000.0) * 0.05;
                cand.Score = score;

                if (!bestCand || cand.Score > bestCand->Score)
                {
                    bestCand = &cand;
                }
            }

            if (!bestCand || !bestCand->Spline)
                return false;

            const float bestLen = bestCand->LengthCm;
            const int numSamples = std::clamp(static_cast<int>(std::ceil(bestLen / 150.0f)), 48, 1200);
            std::vector<SDK::FVector> rawPts;
            rawPts.reserve(static_cast<size_t>(numSamples) + 1);
            for (int i = 0; i <= numSamples; ++i)
            {
                const float dist = (bestLen * static_cast<float>(i)) / static_cast<float>(numSamples);
                const SDK::FVector loc = bestCand->Spline->GetLocationAtDistanceAlongSpline(dist, SDK::ESplineCoordinateSpace::World);
                if (IsFiniteVec(loc))
                {
                    rawPts.push_back(loc);
                }
            }

            if (rawPts.size() < 4)
                return false;

            const bool bClosedLoop = bIsLapsMode || bestCand->bClosedLoop;
            FinalizeRoutePolyline(rawPts, ETrackRouteSource::SplineActor, bClosedLoop, ctx);
            return g_TrackRoute.bInitialized;
        }

        struct PieceGraphNode
        {
            SDK::FVector Center{ 0.0, 0.0, 0.0 };
            std::vector<SDK::FVector> Entries;
            std::vector<SDK::FVector> Exits;
            int ParentIdx = -1;
            bool bIsStart = false;
            bool bIsFinish = false;
        };

        void BestPieceSocketLink(
            const PieceGraphNode& fromNode,
            const PieceGraphNode& toNode,
            double& outDistCm,
            double& outDzCm)
        {
            const SDK::FVector fallbackExit = fromNode.Center;
            const SDK::FVector fallbackEntry = toNode.Center;
            const size_t exitCount = fromNode.Exits.empty() ? 1 : fromNode.Exits.size();
            const size_t entryCount = toNode.Entries.empty() ? 1 : toNode.Entries.size();

            double bestSq = 1e30;
            double bestDz = 0.0;
            for (size_t ei = 0; ei < exitCount; ++ei)
            {
                const SDK::FVector& ex = fromNode.Exits.empty() ? fallbackExit : fromNode.Exits[ei];
                for (size_t ni = 0; ni < entryCount; ++ni)
                {
                    const SDK::FVector& en = toNode.Entries.empty() ? fallbackEntry : toNode.Entries[ni];
                    const double dSq = DistSq3D(ex, en);
                    if (dSq < bestSq)
                    {
                        bestSq = dSq;
                        bestDz = en.Z - ex.Z;
                    }
                }
            }

            outDistCm = (bestSq < 1e29) ? std::sqrt(bestSq) : 1e15;
            outDzCm = bestDz;
        }

        bool RunPieceChainDijkstra(
            const std::vector<PieceGraphNode>& nodes,
            int startIdx,
            int endIdx,
            double maxGapCm,
            std::vector<size_t>& outChain)
        {
            outChain.clear();
            const size_t n = nodes.size();
            if (startIdx < 0 || endIdx < 0 ||
                static_cast<size_t>(startIdx) >= n || static_cast<size_t>(endIdx) >= n ||
                startIdx == endIdx)
            {
                return false;
            }

            constexpr double kInf = 1e30;
            std::vector<double> dist(n, kInf);
            std::vector<int> prev(n, -1);
            using QueueItem = std::pair<double, int>;
            std::priority_queue<QueueItem, std::vector<QueueItem>, std::greater<QueueItem>> pq;

            dist[static_cast<size_t>(startIdx)] = 0.0;
            pq.push({ 0.0, startIdx });

            while (!pq.empty())
            {
                const auto [curCost, u] = pq.top();
                pq.pop();

                if (curCost > dist[static_cast<size_t>(u)] + 1e-6)
                    continue;
                if (u == endIdx)
                    break;

                const PieceGraphNode& fromNode = nodes[static_cast<size_t>(u)];
                for (size_t v = 0; v < n; ++v)
                {
                    if (static_cast<int>(v) == u)
                        continue;

                    // Do not traverse an authored parent link backward.
                    if (fromNode.ParentIdx == static_cast<int>(v))
                        continue;

                    double gapDist = 1e15;
                    double dz = 0.0;
                    BestPieceSocketLink(fromNode, nodes[v], gapDist, dz);

                    double edgeCost = kInf;
                    if (nodes[v].ParentIdx == u)
                    {
                        // Authored parent -> child connection is strongly preferred.
                        edgeCost = gapDist * 0.25 + 5.0;
                    }
                    else if (gapDist <= 450.0)
                    {
                        // Snapped / touching sockets (<= 4.5m).
                        edgeCost = gapDist * 0.65 + 25.0;
                    }
                    else if (gapDist <= 3500.0)
                    {
                        // Short drop / jump / ramp gap (<= 35m).
                        edgeCost = gapDist * 1.25 + ((dz > 350.0) ? dz * 2.5 : 0.0) + 150.0;
                    }
                    else if (gapDist <= maxGapCm)
                    {
                        // Larger drop / cannon / teleporter gap; penalize uphill jumps so drops win.
                        edgeCost = gapDist * 2.5 + ((dz > 400.0) ? dz * 4.0 : 0.0) + 3000.0;
                    }
                    else
                    {
                        continue;
                    }

                    const double nextCost = curCost + edgeCost;
                    if (nextCost < dist[v])
                    {
                        dist[v] = nextCost;
                        prev[v] = u;
                        pq.push({ nextCost, static_cast<int>(v) });
                    }
                }
            }

            if (dist[static_cast<size_t>(endIdx)] >= kInf * 0.5)
                return false;

            int cur = endIdx;
            std::unordered_set<int> guard;
            while (cur >= 0 && guard.find(cur) == guard.end() && outChain.size() < 2048)
            {
                guard.insert(cur);
                outChain.push_back(static_cast<size_t>(cur));
                if (cur == startIdx)
                    break;
                cur = prev[static_cast<size_t>(cur)];
            }

            if (outChain.empty() || outChain.back() != static_cast<size_t>(startIdx))
            {
                outChain.clear();
                return false;
            }

            std::reverse(outChain.begin(), outChain.end());
            return outChain.size() >= 2;
        }

        bool BuildPieceGraphRoute(
            const std::vector<PieceGraphNode>& nodes,
            int startIdx,
            int endIdx,
            bool bIsLapsMode,
            const TrackWorldContext& ctx,
            const char* pieceSystemPrefix)
        {
            if (nodes.size() < 2)
                return false;

            // Strategy A: Walk authored parent links backward from Finish -> Start.
            std::vector<size_t> parentChain;
            bool bParentReachedStart = false;
            if (endIdx >= 0 && static_cast<size_t>(endIdx) < nodes.size())
            {
                std::unordered_set<size_t> visited;
                int cur = endIdx;
                while (cur >= 0 &&
                       static_cast<size_t>(cur) < nodes.size() &&
                       visited.find(static_cast<size_t>(cur)) == visited.end() &&
                       parentChain.size() < 1024)
                {
                    visited.insert(static_cast<size_t>(cur));
                    parentChain.push_back(static_cast<size_t>(cur));
                    if (cur == startIdx || nodes[static_cast<size_t>(cur)].bIsStart)
                    {
                        bParentReachedStart = true;
                        break;
                    }
                    cur = nodes[static_cast<size_t>(cur)].ParentIdx;
                }
                std::reverse(parentChain.begin(), parentChain.end());
            }

            std::vector<size_t> chain;
            bool bReachedStart = false;
            bool bReachedFinish = false;
            std::string methodTag = pieceSystemPrefix ? pieceSystemPrefix : "Pieces";

            if (bParentReachedStart && parentChain.size() >= 2)
            {
                chain = std::move(parentChain);
                bReachedStart = true;
                bReachedFinish = true;
                methodTag += ":ParentChain";
            }
            else
            {
                // Strategy B: Directed Dijkstra shortest path from Start -> Finish across all sockets & gaps.
                std::vector<size_t> dijkstraChain;
                bool bFoundDijkstra = RunPieceChainDijkstra(nodes, startIdx, endIdx, 35000.0, dijkstraChain);
                if (!bFoundDijkstra)
                {
                    bFoundDijkstra = RunPieceChainDijkstra(nodes, startIdx, endIdx, 90000.0, dijkstraChain);
                }

                if (bFoundDijkstra && dijkstraChain.size() >= 2)
                {
                    chain = std::move(dijkstraChain);
                    bReachedStart = true;
                    bReachedFinish = true;
                    methodTag += ":Dijkstra";
                }
                else if (parentChain.size() >= 2)
                {
                    chain = std::move(parentChain);
                    bReachedStart = bParentReachedStart;
                    bReachedFinish = true;
                    methodTag += ":PartialParent";
                }
                else if (startIdx >= 0 && static_cast<size_t>(startIdx) < nodes.size())
                {
                    // Last-resort greedy walk if Finish piece could not be identified at all.
                    std::unordered_set<size_t> used;
                    int cur = startIdx;
                    while (cur >= 0 && used.find(static_cast<size_t>(cur)) == used.end() && chain.size() < 1024)
                    {
                        used.insert(static_cast<size_t>(cur));
                        chain.push_back(static_cast<size_t>(cur));
                        if (cur == endIdx || nodes[static_cast<size_t>(cur)].bIsFinish)
                        {
                            bReachedFinish = true;
                            break;
                        }

                        int nextIdx = -1;
                        double bestScore = 35000.0;
                        for (size_t i = 0; i < nodes.size(); ++i)
                        {
                            if (used.find(i) != used.end())
                                continue;
                            double gapDist = 1e15;
                            double dz = 0.0;
                            BestPieceSocketLink(nodes[static_cast<size_t>(cur)], nodes[i], gapDist, dz);
                            if (gapDist > 35000.0)
                                continue;
                            const double score = (nodes[i].ParentIdx == cur)
                                ? (gapDist * 0.25)
                                : (gapDist + ((dz > 350.0) ? dz * 2.5 : 0.0));
                            if (score < bestScore)
                            {
                                bestScore = score;
                                nextIdx = static_cast<int>(i);
                            }
                        }
                        cur = nextIdx;
                    }
                    bReachedStart = !chain.empty();
                    methodTag += ":GreedyFallback";
                }
            }

            if (chain.size() < 2)
                return false;

            auto pickClosestSocket = [](const std::vector<SDK::FVector>& sockets, const SDK::FVector& refPt, bool bHasRef, SDK::FVector& outPt) -> bool
            {
                if (sockets.empty())
                    return false;
                if (!bHasRef || sockets.size() == 1)
                {
                    outPt = sockets[0];
                    return true;
                }
                size_t bestIdx = 0;
                double bestSq = 1e30;
                for (size_t i = 0; i < sockets.size(); ++i)
                {
                    const double dSq = DistSq3D(sockets[i], refPt);
                    if (dSq < bestSq)
                    {
                        bestSq = dSq;
                        bestIdx = i;
                    }
                }
                outPt = sockets[bestIdx];
                return true;
            };

            std::vector<SDK::FVector> rawPts;
            rawPts.reserve(chain.size() * 3 + 2);
            for (size_t ci = 0; ci < chain.size(); ++ci)
            {
                const PieceGraphNode& n = nodes[chain[ci]];

                SDK::FVector entryRef{};
                bool bHasEntryRef = false;
                if (!rawPts.empty())
                {
                    entryRef = rawPts.back();
                    bHasEntryRef = true;
                }
                else if (ctx.bHasStartPos)
                {
                    entryRef = ctx.StartPos;
                    bHasEntryRef = true;
                }

                SDK::FVector exitRef{};
                bool bHasExitRef = false;
                if (ci + 1 < chain.size())
                {
                    const PieceGraphNode& nextN = nodes[chain[ci + 1]];
                    exitRef = nextN.Entries.empty() ? nextN.Center : nextN.Entries[0];
                    bHasExitRef = true;
                }
                else if (ctx.bHasFinishPos)
                {
                    exitRef = ctx.FinishPos;
                    bHasExitRef = true;
                }

                SDK::FVector entryPt{};
                SDK::FVector exitPt{};
                const bool bHasEntry = pickClosestSocket(n.Entries, entryRef, bHasEntryRef, entryPt);
                const bool bHasExit = pickClosestSocket(n.Exits, exitRef, bHasExitRef, exitPt);
                AppendPieceWaypointsClean(rawPts, entryPt, bHasEntry, n.Center, true, exitPt, bHasExit);
            }

            if (ctx.bHasFinishPos && !rawPts.empty())
            {
                const double endToFinSq = DistSq3D(rawPts.back(), ctx.FinishPos);
                if (endToFinSq > (200.0 * 200.0) && endToFinSq < (25000.0 * 25000.0))
                {
                    rawPts.push_back(ctx.FinishPos);
                }
            }

            if (rawPts.size() < 3)
                return false;

            FinalizeRoutePolyline(
                rawPts,
                ETrackRouteSource::MapPieceChain,
                bIsLapsMode,
                ctx,
                nodes.size(),
                methodTag.c_str(),
                chain.size(),
                bReachedStart,
                bReachedFinish);
            return g_TrackRoute.bInitialized;
        }

        bool TryBuildFromMBPieces(
            bool bIsLapsMode,
            const TrackWorldContext& ctx)
        {
            SDK::UClass* mbPieceClass = SDK::AMBPiece::StaticClass();
            if (!mbPieceClass)
                return false;

            std::vector<PieceGraphNode> nodes;
            std::vector<int32_t> parentRuntimeIds;
            std::unordered_map<int32_t, size_t> idToIndex;

            ForEachLiveWorldActor(ctx.World, [&](SDK::AActor* actor)
            {
                if (!actor->IsA(mbPieceClass))
                    return;
                auto* piece = static_cast<SDK::AMBPiece*>(actor);
                const SDK::EMBPieceRole role = piece->GetRole();
                if (role == SDK::EMBPieceRole::Obstacle)
                    return;

                const SDK::FVector center = piece->K2_GetActorLocation();
                if (!IsFiniteVec(center))
                    return;

                PieceGraphNode node{};
                node.Center = center;
                node.bIsStart = (role == SDK::EMBPieceRole::Start);
                node.bIsFinish = piece->IsFinish() || (role == SDK::EMBPieceRole::Finish);

                int32_t runtimeId = -1;
                int32_t parentRuntimeId = -1;
                SDK::UMBPieceComponent* comp = piece->GetPieceComponent();
                if (MemoryHelpers::IsValidLiveUObject(comp))
                {
                    runtimeId = comp->GetRuntimeId();
                    parentRuntimeId = comp->GetParentRuntimeId();
                }

                SDK::TArray<SDK::FTransform> entryXf{};
                piece->GetEntrySocketTransforms(&entryXf);
                for (int k = 0; k < entryXf.Num(); ++k)
                {
                    const SDK::FVector& t = entryXf[k].Translation;
                    if (IsFiniteVec(t) && DistSq3D(t, center) < (8000.0 * 8000.0))
                    {
                        node.Entries.push_back(t);
                    }
                }

                SDK::TArray<SDK::FTransform> exitXf{};
                piece->GetExitSocketTransforms(&exitXf);
                for (int k = 0; k < exitXf.Num(); ++k)
                {
                    const SDK::FVector& t = exitXf[k].Translation;
                    if (IsFiniteVec(t) && DistSq3D(t, center) < (8000.0 * 8000.0))
                    {
                        node.Exits.push_back(t);
                    }
                }

                const size_t idx = nodes.size();
                if (runtimeId >= 0)
                    idToIndex[runtimeId] = idx;
                parentRuntimeIds.push_back(parentRuntimeId);
                nodes.push_back(std::move(node));
            });

            if (nodes.size() < 2)
                return false;

            for (size_t i = 0; i < nodes.size(); ++i)
            {
                if (parentRuntimeIds[i] >= 0)
                {
                    auto it = idToIndex.find(parentRuntimeIds[i]);
                    if (it != idToIndex.end() && it->second != i)
                    {
                        nodes[i].ParentIdx = static_cast<int>(it->second);
                    }
                }
            }

            int startIdx = -1;
            int endIdx = -1;
            for (size_t i = 0; i < nodes.size(); ++i)
            {
                if (startIdx < 0 && nodes[i].bIsStart)
                    startIdx = static_cast<int>(i);
                if (endIdx < 0 && nodes[i].bIsFinish)
                    endIdx = static_cast<int>(i);
            }

            if (startIdx < 0 && ctx.bHasStartPos)
            {
                double bestSq = 1e30;
                for (size_t i = 0; i < nodes.size(); ++i)
                {
                    const double dSq = DistSq3D(nodes[i].Center, ctx.StartPos);
                    if (dSq < bestSq)
                    {
                        bestSq = dSq;
                        startIdx = static_cast<int>(i);
                    }
                }
            }
            if (endIdx < 0 && ctx.bHasFinishPos)
            {
                double bestSq = 1e30;
                for (size_t i = 0; i < nodes.size(); ++i)
                {
                    const double dSq = DistSq3D(nodes[i].Center, ctx.FinishPos);
                    if (dSq < bestSq)
                    {
                        bestSq = dSq;
                        endIdx = static_cast<int>(i);
                    }
                }
            }

            return BuildPieceGraphRoute(nodes, startIdx, endIdx, bIsLapsMode, ctx, "MBPiece");
        }

        bool TryBuildFromMapPieces(
            SDK::AMarbleRaceGameState* gameState,
            bool bIsLapsMode,
            const TrackWorldContext& ctx)
        {
            // Try Map Builder 2.0 (AMBPiece) first if present in the world.
            if (TryBuildFromMBPieces(bIsLapsMode, ctx))
                return true;

            SDK::UClass* pieceClass = SDK::AMapPiece::StaticClass();
            if (!pieceClass)
                return false;

            std::vector<PieceGraphNode> nodes;
            std::vector<SDK::AMapPiece*> piecePtrs;
            std::unordered_map<SDK::AMapPiece*, size_t> ptrToIdx;

            ForEachLiveWorldActor(ctx.World, [&](SDK::AActor* actor)
            {
                if (!actor->IsA(pieceClass))
                    return;
                auto* piece = static_cast<SDK::AMapPiece*>(actor);
                const SDK::FVector center = piece->K2_GetActorLocation();
                if (!IsFiniteVec(center))
                    return;

                PieceGraphNode node{};
                node.Center = center;
                node.bIsStart = (piece->_bisStarterPiece != 0);

                const SDK::FVector entry = piece->GetEntryPointSnapLocation();
                if (IsNonZeroFiniteVec(entry) && DistSq3D(entry, center) < (8000.0 * 8000.0))
                {
                    node.Entries.push_back(entry);
                }

                const SDK::FVector exit = piece->GetExitPointSnapLocation();
                if (IsNonZeroFiniteVec(exit) && DistSq3D(exit, center) < (8000.0 * 8000.0))
                {
                    node.Exits.push_back(exit);
                }

                ptrToIdx[piece] = nodes.size();
                piecePtrs.push_back(piece);
                nodes.push_back(std::move(node));
            });

            if (nodes.size() < 2)
                return false;

            for (size_t i = 0; i < nodes.size(); ++i)
            {
                SDK::AMapPiece* parent = piecePtrs[i]->_ParentMapPiece;
                if (IsLiveNonArchetypeObject(parent))
                {
                    auto it = ptrToIdx.find(parent);
                    if (it != ptrToIdx.end() && it->second != i)
                    {
                        nodes[i].ParentIdx = static_cast<int>(it->second);
                    }
                }
            }

            int startIdx = -1;
            for (size_t i = 0; i < nodes.size(); ++i)
            {
                if (nodes[i].bIsStart)
                {
                    startIdx = static_cast<int>(i);
                    break;
                }
            }
            if (startIdx < 0 && ctx.bHasStartPos)
            {
                double bestSq = 1e30;
                for (size_t i = 0; i < nodes.size(); ++i)
                {
                    const double dSq = DistSq3D(nodes[i].Center, ctx.StartPos);
                    if (dSq < bestSq)
                    {
                        bestSq = dSq;
                        startIdx = static_cast<int>(i);
                    }
                }
            }

            int endIdx = -1;
            if (IsLiveNonArchetypeObject(gameState) &&
                IsLiveNonArchetypeObject(gameState->FinishPiece) &&
                gameState->FinishPiece->IsA(pieceClass))
            {
                auto it = ptrToIdx.find(static_cast<SDK::AMapPiece*>(gameState->FinishPiece));
                if (it != ptrToIdx.end())
                {
                    endIdx = static_cast<int>(it->second);
                    nodes[it->second].bIsFinish = true;
                }
            }
            if (endIdx < 0 && ctx.bHasFinishPos)
            {
                double bestSq = 1e30;
                for (size_t i = 0; i < nodes.size(); ++i)
                {
                    const double dSq = DistSq3D(nodes[i].Center, ctx.FinishPos);
                    if (dSq < bestSq)
                    {
                        bestSq = dSq;
                        endIdx = static_cast<int>(i);
                    }
                }
                if (endIdx >= 0)
                {
                    nodes[static_cast<size_t>(endIdx)].bIsFinish = true;
                }
            }

            return BuildPieceGraphRoute(nodes, startIdx, endIdx, bIsLapsMode, ctx, "MapPiece");
        }

        bool TryBuildFromCheckpoints(
            bool bIsLapsMode,
            const TrackWorldContext& ctx)
        {
            if (ctx.OrderedCheckpoints.size() < 2)
                return false;

            std::vector<SDK::FVector> rawPts;
            rawPts.reserve(ctx.OrderedCheckpoints.size() + 2);
            if (ctx.bHasStartPos && !bIsLapsMode)
                rawPts.push_back(ctx.StartPos);
            for (SDK::ACheckpoint* cp : ctx.OrderedCheckpoints)
            {
                if (!IsLiveNonArchetypeObject(cp))
                    continue;
                const SDK::FVector loc = cp->K2_GetActorLocation();
                if (IsFiniteVec(loc))
                    rawPts.push_back(loc);
            }
            if (bIsLapsMode && !rawPts.empty())
                rawPts.push_back(rawPts.front());
            else if (ctx.bHasFinishPos)
                rawPts.push_back(ctx.FinishPos);

            FinalizeRoutePolyline(rawPts, ETrackRouteSource::Checkpoints, bIsLapsMode, ctx);
            return g_TrackRoute.bInitialized;
        }

        bool TryBuildFromMapTiles(const TrackWorldContext& ctx)
        {
            SDK::UClass* tileClass = SDK::AMapTile::StaticClass();
            if (!tileClass)
                return false;

            std::vector<SDK::AMapTile*> tiles;
            ForEachLiveWorldActor(ctx.World, [&](SDK::AActor* actor)
            {
                if (!actor->IsA(tileClass))
                    return;
                auto* tile = static_cast<SDK::AMapTile*>(actor);
                if (tile->bQueuedForDespawn || tile->bIsShortcut)
                    return;
                tiles.push_back(tile);
            });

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
            if (ctx.bHasFinishPos)
                rawPts.push_back(ctx.FinishPos);

            FinalizeRoutePolyline(rawPts, ETrackRouteSource::MapTiles, false, ctx, tiles.size());
            return g_TrackRoute.bInitialized;
        }

        TrackWorldContext CollectTrackWorldContext(
            SDK::AMarbleRaceGameMode* gameMode,
            SDK::AMarbleRaceGameState* gameState,
            SDK::AFinishLine* finishLine)
        {
            TrackWorldContext ctx{};
            ctx.World = SDK::UWorld::GetWorld();
            if (IsLiveNonArchetypeObject(finishLine) && !finishLine->IsActorBeingDestroyed())
            {
                ctx.FinishLineActor = finishLine;
                ctx.FinishPos = finishLine->K2_GetActorLocation();
                ctx.bHasFinishPos = IsFiniteVec(ctx.FinishPos);
            }

            if (IsLiveNonArchetypeObject(gameState) &&
                IsLiveNonArchetypeObject(gameState->StartPiece) &&
                !gameState->StartPiece->IsActorBeingDestroyed())
            {
                ctx.StartPos = gameState->StartPiece->K2_GetActorLocation();
                ctx.bHasStartPos = IsFiniteVec(ctx.StartPos);
                ctx.bStartPosIsExplicit = ctx.bHasStartPos;
            }

            if (!ctx.bHasFinishPos &&
                IsLiveNonArchetypeObject(gameState) &&
                IsLiveNonArchetypeObject(gameState->FinishPiece) &&
                !gameState->FinishPiece->IsActorBeingDestroyed())
            {
                ctx.FinishPos = gameState->FinishPiece->K2_GetActorLocation();
                ctx.bHasFinishPos = IsFiniteVec(ctx.FinishPos);
            }

            // Collect ordered checkpoints from ALapsGameState / AMarbleLapsRaceGameMode first if available.
            std::unordered_set<SDK::ACheckpoint*> seenCheckpoints;
            auto pushCheckpoint = [&](SDK::ACheckpoint* cp)
            {
                if (!IsLiveNonArchetypeObject(cp) || cp->IsActorBeingDestroyed())
                    return;
                if (seenCheckpoints.find(cp) != seenCheckpoints.end())
                    return;
                seenCheckpoints.insert(cp);
                ctx.OrderedCheckpoints.push_back(cp);
                if (cp->bIsFinishLine && !ctx.bHasFinishCheckpointPos)
                {
                    const SDK::FVector loc = cp->K2_GetActorLocation();
                    if (IsFiniteVec(loc))
                    {
                        ctx.FinishCheckpointPos = loc;
                        ctx.bHasFinishCheckpointPos = true;
                    }
                }
            };

            if (IsLiveNonArchetypeObject(gameState) &&
                gameState->IsA(SDK::ALapsGameState::StaticClass()))
            {
                auto* lapsGS = static_cast<SDK::ALapsGameState*>(gameState);
                for (int i = 0; i < lapsGS->Checkpoints.Num(); ++i)
                    pushCheckpoint(lapsGS->Checkpoints[i]);
            }
            if (ctx.OrderedCheckpoints.empty() &&
                IsLiveNonArchetypeObject(gameMode) &&
                gameMode->IsA(SDK::AMarbleLapsRaceGameMode::StaticClass()))
            {
                auto* lapsGM = static_cast<SDK::AMarbleLapsRaceGameMode*>(gameMode);
                for (int i = 0; i < lapsGM->Checkpoints.Num(); ++i)
                    pushCheckpoint(lapsGM->Checkpoints[i]);
            }

            SDK::UClass* finishClass = SDK::AFinishLine::StaticClass();
            SDK::UClass* cpClass = SDK::ACheckpoint::StaticClass();
            SDK::UClass* mapPieceClass = SDK::AMapPiece::StaticClass();
            SDK::UClass* mapStartClass = SDK::AMapStartPiece::StaticClass();
            SDK::UClass* mbPieceClass = SDK::AMBPiece::StaticClass();
            SDK::UClass* mapTileClass = SDK::AMapTile::StaticClass();
            SDK::UClass* splineActorClass = SDK::ASplineActor::StaticClass();
            SDK::UClass* marbleClass = SDK::AMarble::StaticClass();
            SDK::UClass* playerStartClass = SDK::AMOSPlayerStart::StaticClass();

            SDK::FVector playerStartPos{};
            bool bHasPlayerStartPos = false;
            SDK::FVector marbleSum{ 0.0, 0.0, 0.0 };

            ForEachLiveWorldActor(ctx.World, [&](SDK::AActor* actor)
            {
                if (finishClass && actor->IsA(finishClass))
                {
                    if (!ctx.FinishLineActor)
                    {
                        ctx.FinishLineActor = static_cast<SDK::AFinishLine*>(actor);
                        if (!ctx.bHasFinishPos)
                        {
                            const SDK::FVector loc = actor->K2_GetActorLocation();
                            if (IsFiniteVec(loc))
                            {
                                ctx.FinishPos = loc;
                                ctx.bHasFinishPos = true;
                            }
                        }
                    }
                }
                else if (cpClass && actor->IsA(cpClass))
                {
                    pushCheckpoint(static_cast<SDK::ACheckpoint*>(actor));
                }
                else if (mapPieceClass && actor->IsA(mapPieceClass))
                {
                    ctx.MapPieceCount++;
                    auto* mp = static_cast<SDK::AMapPiece*>(actor);
                    if (!ctx.bStartPosIsExplicit && (mp->_bisStarterPiece || (mapStartClass && actor->IsA(mapStartClass))))
                    {
                        const SDK::FVector loc = mp->K2_GetActorLocation();
                        if (IsFiniteVec(loc))
                        {
                            ctx.StartPos = loc;
                            ctx.bHasStartPos = true;
                            ctx.bStartPosIsExplicit = true;
                        }
                    }
                }
                else if (mbPieceClass && actor->IsA(mbPieceClass))
                {
                    auto* mb = static_cast<SDK::AMBPiece*>(actor);
                    const SDK::EMBPieceRole role = mb->GetRole();
                    if (role != SDK::EMBPieceRole::Obstacle)
                    {
                        ctx.MBPieceCount++;
                        if (!ctx.bStartPosIsExplicit && role == SDK::EMBPieceRole::Start)
                        {
                            const SDK::FVector loc = mb->K2_GetActorLocation();
                            if (IsFiniteVec(loc))
                            {
                                ctx.StartPos = loc;
                                ctx.bHasStartPos = true;
                                ctx.bStartPosIsExplicit = true;
                            }
                        }
                        if (!ctx.bHasFinishPos && (mb->IsFinish() || role == SDK::EMBPieceRole::Finish))
                        {
                            const SDK::FVector loc = mb->K2_GetActorLocation();
                            if (IsFiniteVec(loc))
                            {
                                ctx.FinishPos = loc;
                                ctx.bHasFinishPos = true;
                            }
                        }
                    }
                }
                else if (mapTileClass && actor->IsA(mapTileClass))
                {
                    auto* tile = static_cast<SDK::AMapTile*>(actor);
                    if (!tile->bQueuedForDespawn && !tile->bIsShortcut)
                        ctx.MapTileCount++;
                }
                else if (splineActorClass && actor->IsA(splineActorClass))
                {
                    ctx.SplineActorCount++;
                }
                else if (marbleClass && actor->IsA(marbleClass))
                {
                    auto* marble = static_cast<SDK::AMarble*>(actor);
                    if (!IsMarbleInactiveOrGhost(marble) && ctx.ActiveMarblePositions.size() < 32)
                    {
                        const SDK::FVector pos = GetMarblePosFast(marble);
                        if (IsFiniteVec(pos))
                        {
                            ctx.ActiveMarblePositions.push_back(pos);
                            marbleSum.X += pos.X;
                            marbleSum.Y += pos.Y;
                            marbleSum.Z += pos.Z;
                        }
                    }
                }
                else if (!bHasPlayerStartPos && playerStartClass && actor->IsA(playerStartClass))
                {
                    const SDK::FVector loc = actor->K2_GetActorLocation();
                    if (IsFiniteVec(loc))
                    {
                        playerStartPos = loc;
                        bHasPlayerStartPos = true;
                    }
                }
            });

            if (!ctx.bHasFinishPos && ctx.bHasFinishCheckpointPos)
            {
                ctx.FinishPos = ctx.FinishCheckpointPos;
                ctx.bHasFinishPos = true;
            }

            if (!ctx.bHasStartPos)
            {
                if (bHasPlayerStartPos)
                {
                    ctx.StartPos = playerStartPos;
                    ctx.bHasStartPos = true;
                }
                else if (!ctx.ActiveMarblePositions.empty())
                {
                    const double inv = 1.0 / static_cast<double>(ctx.ActiveMarblePositions.size());
                    ctx.StartPos = SDK::FVector{ marbleSum.X * inv, marbleSum.Y * inv, marbleSum.Z * inv };
                    ctx.bHasStartPos = IsFiniteVec(ctx.StartPos);
                }
            }

            if (ctx.OrderedCheckpoints.size() >= 2)
            {
                std::sort(ctx.OrderedCheckpoints.begin(), ctx.OrderedCheckpoints.end(),
                    [](SDK::ACheckpoint* a, SDK::ACheckpoint* b)
                    {
                        if (a->bIsFinishLine != b->bIsFinishLine)
                            return !a->bIsFinishLine;
                        return a->CheckpointNumber < b->CheckpointNumber;
                    });
            }

            return ctx;
        }

        void EnsureTrackRouteBuilt(
            SDK::AMarbleRaceGameMode* gameMode,
            SDK::AMarbleRaceGameState* gameState,
            SDK::AFinishLine* finishLine,
            bool bForceRebuild)
        {
            const auto now = std::chrono::steady_clock::now();
            const bool bGameModeChanged = (g_TrackRoute.BuiltForGameMode.GetIfValid() != gameMode);
            const auto sinceLastAttempt = (g_TrackRoute.LastBuildAttempt != std::chrono::steady_clock::time_point{})
                ? (now - g_TrackRoute.LastBuildAttempt)
                : std::chrono::milliseconds(10000);

            bool bWantUpgradeCheck = false;
            if (!bForceRebuild && !bGameModeChanged && g_TrackRoute.bInitialized)
            {
                if (g_TrackRoute.Source == ETrackRouteSource::MapTiles &&
                    (now - g_TrackRoute.BuiltAt) >= std::chrono::milliseconds(1500))
                {
                    bWantUpgradeCheck = true;
                }
                else if (g_TrackRoute.Source != ETrackRouteSource::RouteProvider &&
                         !g_TrackRoute.bHadRouteProvider &&
                         sinceLastAttempt >= std::chrono::milliseconds(1500))
                {
                    // Check cheaply if director->RouteProvider appeared after race start.
                    if (FindActiveRouteProviderObject(gameMode, gameState, SDK::UWorld::GetWorld()) != nullptr)
                        bWantUpgradeCheck = true;
                    else
                        g_TrackRoute.LastBuildAttempt = now;
                }
                else if (g_TrackRoute.Source == ETrackRouteSource::MapPieceChain &&
                         (now - g_TrackRoute.BuiltAt) < std::chrono::seconds(15) &&
                         sinceLastAttempt >= std::chrono::milliseconds(2000))
                {
                    // Community maps can stream/spawn pieces over a few frames; check if piece count grew.
                    bWantUpgradeCheck = true;
                }

                if (!bWantUpgradeCheck)
                    return;
            }

            if (!bForceRebuild && !bGameModeChanged && !bWantUpgradeCheck &&
                sinceLastAttempt < std::chrono::milliseconds(1200))
            {
                return;
            }

            const TrackWorldContext ctx = CollectTrackWorldContext(gameMode, gameState, finishLine);

            // If we only triggered an upgrade check for MapPieceChain, skip rebuild unless piece count actually increased.
            if (bWantUpgradeCheck &&
                g_TrackRoute.bInitialized &&
                g_TrackRoute.Source == ETrackRouteSource::MapPieceChain)
            {
                const size_t currentPieces = (ctx.MBPieceCount > 0) ? ctx.MBPieceCount : ctx.MapPieceCount;
                if (currentPieces <= g_TrackRoute.SourcePieceCount)
                {
                    g_TrackRoute.LastBuildAttempt = now;
                    return;
                }
            }

            const ETrackRouteSource prevSource = g_TrackRoute.Source;
            const bool bWasMapTilesRefresh =
                g_TrackRoute.bInitialized &&
                prevSource == ETrackRouteSource::MapTiles &&
                !bForceRebuild && !bGameModeChanged;

            if (bGameModeChanged || bForceRebuild)
            {
                g_TrackRoute.MarbleHints.clear();
                g_TrackRoute.bLoggedFallback = false;
                g_TrackRoute.bHadRouteProvider = false;
            }

            g_TrackRoute.LastBuildAttempt = now;
            g_TrackRoute.BuiltForGameMode.Store(gameMode);
            g_TrackRoute.FallbackFinishPos = ctx.FinishPos;
            g_TrackRoute.bHasFallbackFinishPos = ctx.bHasFinishPos;
            g_TrackRoute.LastLapsCheckpointCount = static_cast<int>(ctx.OrderedCheckpoints.size());

            // Preserve existing valid route in case an upgrade attempt unexpectedly finds nothing.
            const bool bHadValidRoute = g_TrackRoute.bInitialized;
            TrackRouteCache backup{};
            if (bHadValidRoute && bWantUpgradeCheck)
            {
                backup.bInitialized = g_TrackRoute.bInitialized;
                backup.Source = g_TrackRoute.Source;
                backup.bIsClosedLoop = g_TrackRoute.bIsClosedLoop;
                backup.TotalLengthCm = g_TrackRoute.TotalLengthCm;
                backup.FinishDistCm = g_TrackRoute.FinishDistCm;
                backup.MaxRawSegmentCm = g_TrackRoute.MaxRawSegmentCm;
                backup.MinRouteZ = g_TrackRoute.MinRouteZ;
                backup.bHasMinRouteZ = g_TrackRoute.bHasMinRouteZ;
                backup.SourcePieceCount = g_TrackRoute.SourcePieceCount;
                backup.UsedChainPieceCount = g_TrackRoute.UsedChainPieceCount;
                backup.bChainReachedStart = g_TrackRoute.bChainReachedStart;
                backup.bChainReachedFinish = g_TrackRoute.bChainReachedFinish;
                backup.BuildMethod = g_TrackRoute.BuildMethod;
                backup.Points = g_TrackRoute.Points;
                backup.BuiltAt = g_TrackRoute.BuiltAt;
            }

            g_TrackRoute.bInitialized = false;
            g_TrackRoute.Points.clear();
            g_TrackRoute.Source = ETrackRouteSource::None;
            g_TrackRoute.TotalLengthCm = 0.0f;
            g_TrackRoute.FinishDistCm = 0.0f;
            g_TrackRoute.MaxRawSegmentCm = 0.0f;
            g_TrackRoute.MinRouteZ = 0.0f;
            g_TrackRoute.bHasMinRouteZ = false;
            g_TrackRoute.UsedChainPieceCount = 0;
            g_TrackRoute.bChainReachedStart = false;
            g_TrackRoute.bChainReachedFinish = false;
            g_TrackRoute.BuildMethod.clear();

            const bool bIsLapsMode = MemoryHelpers::IsValidLiveUObject(gameMode) &&
                gameMode->IsA(SDK::AMarbleLapsRaceGameMode::StaticClass());

            bool bBuilt = TryBuildFromRouteProvider(gameMode, gameState, bIsLapsMode, ctx);
            if (!bBuilt)
                bBuilt = TryBuildFromSplineActor(gameMode, gameState, bIsLapsMode, ctx);
            if (!bBuilt)
                bBuilt = TryBuildFromMapPieces(gameState, bIsLapsMode, ctx);
            if (!bBuilt)
                bBuilt = TryBuildFromCheckpoints(bIsLapsMode, ctx);
            if (!bBuilt)
                bBuilt = TryBuildFromMapTiles(ctx);

            if (bBuilt)
            {
                if (prevSource != g_TrackRoute.Source)
                {
                    g_TrackRoute.MarbleHints.clear();
                }

                if (!bWasMapTilesRefresh)
                {
                    Logger::Printf("[TrackRanker] Built track route (source=%s, method=%s, pieces=%zu/%zu, start=%d, finish=%d, samples=%zu, maxGap=%.1fm, length=%.1fm, finishAt=%.1fm, loop=%d)\n",
                        TrackRouteSourceToString(g_TrackRoute.Source),
                        g_TrackRoute.BuildMethod.empty() ? "Direct" : g_TrackRoute.BuildMethod.c_str(),
                        g_TrackRoute.UsedChainPieceCount,
                        g_TrackRoute.SourcePieceCount,
                        g_TrackRoute.bChainReachedStart ? 1 : 0,
                        g_TrackRoute.bChainReachedFinish ? 1 : 0,
                        g_TrackRoute.Points.size(),
                        g_TrackRoute.MaxRawSegmentCm / 100.0f,
                        g_TrackRoute.TotalLengthCm / 100.0f,
                        g_TrackRoute.FinishDistCm / 100.0f,
                        g_TrackRoute.bIsClosedLoop ? 1 : 0);
                }
            }
            else if (bHadValidRoute && bWantUpgradeCheck)
            {
                g_TrackRoute.bInitialized = backup.bInitialized;
                g_TrackRoute.Source = backup.Source;
                g_TrackRoute.bIsClosedLoop = backup.bIsClosedLoop;
                g_TrackRoute.TotalLengthCm = backup.TotalLengthCm;
                g_TrackRoute.FinishDistCm = backup.FinishDistCm;
                g_TrackRoute.MaxRawSegmentCm = backup.MaxRawSegmentCm;
                g_TrackRoute.MinRouteZ = backup.MinRouteZ;
                g_TrackRoute.bHasMinRouteZ = backup.bHasMinRouteZ;
                g_TrackRoute.SourcePieceCount = backup.SourcePieceCount;
                g_TrackRoute.UsedChainPieceCount = backup.UsedChainPieceCount;
                g_TrackRoute.bChainReachedStart = backup.bChainReachedStart;
                g_TrackRoute.bChainReachedFinish = backup.bChainReachedFinish;
                g_TrackRoute.BuildMethod = std::move(backup.BuildMethod);
                g_TrackRoute.Points = std::move(backup.Points);
                g_TrackRoute.BuiltAt = backup.BuiltAt;
            }
            else if (ctx.bHasFinishPos)
            {
                g_TrackRoute.Source = ETrackRouteSource::DirectFallback;
                g_TrackRoute.BuiltAt = now;
                if (!g_TrackRoute.bLoggedFallback)
                {
                    g_TrackRoute.bLoggedFallback = true;
                    Logger::Printf("[TrackRanker] Using DirectFallback (splines=%zu, mapPieces=%zu, mbPieces=%zu, checkpoints=%zu, tiles=%zu, hasFinish=%d)\n",
                        ctx.SplineActorCount,
                        ctx.MapPieceCount,
                        ctx.MBPieceCount,
                        ctx.OrderedCheckpoints.size(),
                        ctx.MapTileCount,
                        ctx.bHasFinishPos ? 1 : 0);
                }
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
                    const float dtSec = std::clamp(
                        std::chrono::duration<float>(now - hintIt->second.LastUpdated).count(),
                        0.05f, 4.0f);

                    const SDK::FVector vel = GetMarbleVelFast(marble);
                    const double speedSq = vel.X * vel.X + vel.Y * vel.Y + vel.Z * vel.Z;
                    const float speedCmPerSec = (speedSq > 0.0 && std::isfinite(speedSq))
                        ? static_cast<float>(std::sqrt(speedSq))
                        : 1200.0f;

                    const float backWindow = std::clamp(speedCmPerSec * dtSec * 1.0f + 800.0f, 800.0f, 3000.0f);
                    const float forwardWindow = std::clamp(speedCmPerSec * dtSec * 2.5f + 3000.0f, 3500.0f, 18000.0f);

                    const float winMin = (std::max)(0.0f, prevDist - backWindow);
                    const float winMax = (std::min)(g_TrackRoute.TotalLengthCm, prevDist + forwardWindow);

                    if (ProjectPointOntoPolyline(g_TrackRoute.Points, marbleLoc, true, winMin, winMax, alongCm, perpSq) &&
                        perpSq <= (3500.0 * 3500.0))
                    {
                        bProjected = true;
                    }

                    // Handle closed-loop wrap-around in both directions across the Start/Finish seam.
                    if (g_TrackRoute.bIsClosedLoop)
                    {
                        if (prevDist + forwardWindow > g_TrackRoute.TotalLengthCm)
                        {
                            const float wrapMax = (std::min)(g_TrackRoute.TotalLengthCm, (prevDist + forwardWindow) - g_TrackRoute.TotalLengthCm + 600.0f);
                            float wrapAlong = 0.0f;
                            double wrapPerpSq = 1e30;
                            if (ProjectPointOntoPolyline(g_TrackRoute.Points, marbleLoc, true, 0.0f, wrapMax, wrapAlong, wrapPerpSq) &&
                                wrapPerpSq < perpSq && wrapPerpSq <= (3500.0 * 3500.0))
                            {
                                alongCm = wrapAlong;
                                perpSq = wrapPerpSq;
                                bProjected = true;
                            }
                        }
                        if (prevDist - backWindow < 0.0f)
                        {
                            const float wrapMin = (std::max)(0.0f, g_TrackRoute.TotalLengthCm + (prevDist - backWindow) - 600.0f);
                            float wrapAlong = 0.0f;
                            double wrapPerpSq = 1e30;
                            if (ProjectPointOntoPolyline(g_TrackRoute.Points, marbleLoc, true, wrapMin, g_TrackRoute.TotalLengthCm, wrapAlong, wrapPerpSq) &&
                                wrapPerpSq < perpSq && wrapPerpSq <= (3500.0 * 3500.0))
                            {
                                alongCm = wrapAlong;
                                perpSq = wrapPerpSq;
                                bProjected = true;
                            }
                        }
                    }

                    // Boundary-clamp & high-error escape: if a boost pad, cannon, drop, or shortcut carried the marble
                    // to the edge of the local window (or far off-center), check global projection so it never gets stuck!
                    if (bProjected)
                    {
                        const bool bClampedMax = (winMax < g_TrackRoute.TotalLengthCm - 10.0f) && (alongCm >= winMax - 75.0f);
                        const bool bClampedMin = (winMin > 10.0f) && (alongCm <= winMin + 75.0f);
                        if (bClampedMax || bClampedMin || perpSq > (850.0 * 850.0))
                        {
                            float globalAlong = 0.0f;
                            double globalPerpSq = 1e30;
                            if (ProjectPointOntoPolyline(
                                    g_TrackRoute.Points,
                                    marbleLoc,
                                    false,
                                    0.0f,
                                    g_TrackRoute.TotalLengthCm,
                                    globalAlong,
                                    globalPerpSq))
                            {
                                const double improveFactor = (bClampedMax || bClampedMin) ? 0.92 : 0.65;
                                bool bAcceptGlobal = (globalPerpSq < perpSq * improveFactor);
                                // Guard against marbles falling off-track into the void and snapping onto a lower spiral loop
                                // far ahead of the pack right before KillZ eliminates them, while allowing legitimate steep chutes.
                                if (bAcceptGlobal && !g_TrackRoute.bIsClosedLoop && (globalAlong - prevDist) > 15000.0f)
                                {
                                    const bool bPlungingIntoVoid = (vel.Z < -2200.0);
                                    const double maxAllowedPerpSq = bPlungingIntoVoid ? (1200.0 * 1200.0) : (1500.0 * 1500.0);
                                    if (globalPerpSq > maxAllowedPerpSq)
                                    {
                                        bAcceptGlobal = false;
                                    }
                                }
                                if (bAcceptGlobal)
                                {
                                    alongCm = globalAlong;
                                    perpSq = globalPerpSq;
                                }
                            }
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

                // Finish-proximity sanity check: if a marble is physically right next to the finish line
                // while its windowed hint lagged far behind, force global re-projection immediately.
                if (bProjected && !g_TrackRoute.bIsClosedLoop &&
                    (g_TrackRoute.FinishDistCm - alongCm) > 18000.0f)
                {
                    SDK::FVector finCheckPos{};
                    bool bHasFinCheck = false;
                    if (MemoryHelpers::IsValidLiveUObject(finishLine))
                    {
                        finCheckPos = finishLine->K2_GetActorLocation();
                        bHasFinCheck = IsFiniteVec(finCheckPos);
                    }
                    else if (g_TrackRoute.bHasFallbackFinishPos)
                    {
                        finCheckPos = g_TrackRoute.FallbackFinishPos;
                        bHasFinCheck = IsFiniteVec(finCheckPos);
                    }

                    if (bHasFinCheck && DistSq3D(marbleLoc, finCheckPos) <= (2200.0 * 2200.0))
                    {
                        float globalAlong = alongCm;
                        double globalPerpSq = perpSq;
                        if (ProjectPointOntoPolyline(
                                g_TrackRoute.Points,
                                marbleLoc,
                                false,
                                0.0f,
                                g_TrackRoute.TotalLengthCm,
                                globalAlong,
                                globalPerpSq) &&
                            globalAlong > alongCm)
                        {
                            alongCm = globalAlong;
                            perpSq = globalPerpSq;
                        }
                    }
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

                        int lastCp = g_TrackRoute.LastLapsCheckpointCount;
                        SDK::AMarbleRaceGameState* baseGS = GetActiveRaceGameState(gameMode);
                        if (MemoryHelpers::IsValidLiveUObject(baseGS) &&
                            baseGS->IsA(SDK::ALapsGameState::StaticClass()))
                        {
                            const int gsLastCp = static_cast<SDK::ALapsGameState*>(baseGS)->LastCheckpoint;
                            if (gsLastCp > 0)
                                lastCp = gsLastCp;
                        }

                        float clampedAlongLap = alongCm;
                        // Near start line on early checkpoint -> hasn't completed the lap yet.
                        if (lapsMarble->Checkpoint <= 1 && clampedAlongLap > lapLen * 0.80f)
                        {
                            clampedAlongLap = 0.0f;
                        }
                        // Crossing start/finish on final checkpoint right before Lap increments -> almost 0m left on this lap.
                        else if (lastCp >= 2 && lapsMarble->Checkpoint >= lastCp - 1 && clampedAlongLap < lapLen * 0.15f)
                        {
                            clampedAlongLap = lapLen;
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
            SDK::FVector finPos{};
            bool bHaveFin = false;
            if (MemoryHelpers::IsValidLiveUObject(finishLine))
            {
                finPos = finishLine->K2_GetActorLocation();
                bHaveFin = IsFiniteVec(finPos);
            }
            if (!bHaveFin && g_TrackRoute.bHasFallbackFinishPos)
            {
                finPos = g_TrackRoute.FallbackFinishPos;
                bHaveFin = IsFiniteVec(finPos);
            }

            if (bHaveFin)
            {
                const double distCm = std::sqrt(DistSq3D(marbleLoc, finPos));
                if (std::isfinite(distCm))
                {
                    outDistanceMeters = static_cast<float>(distCm / 100.0);
                    outNormalizedProgress = 0.0f;
                    return true;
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
            g_TrackRoute.MaxRawSegmentCm = 0.0f;
            g_TrackRoute.MinRouteZ = 0.0f;
            g_TrackRoute.bHasMinRouteZ = false;
            g_TrackRoute.FallbackFinishPos = SDK::FVector{ 0.0, 0.0, 0.0 };
            g_TrackRoute.bHasFallbackFinishPos = false;
            g_TrackRoute.SourcePieceCount = 0;
            g_TrackRoute.UsedChainPieceCount = 0;
            g_TrackRoute.bChainReachedStart = false;
            g_TrackRoute.bChainReachedFinish = false;
            g_TrackRoute.BuildMethod.clear();
            g_TrackRoute.bHadRouteProvider = false;
            g_TrackRoute.bLoggedFallback = false;
            g_TrackRoute.LastLapsCheckpointCount = 0;
            g_TrackRoute.Points.clear();
            g_TrackRoute.BuiltAt = {};
            g_TrackRoute.LastBuildAttempt = {};
            g_TrackRoute.BuiltForGameMode.Reset();
            g_TrackRoute.MarbleHints.clear();
            g_TrackRoute.LastPlacement = InternalPlacementSnapshot{};
            g_TrackRoute.LastPlacementUpdate = {};
            g_TrackRoute.LastRankerLogTime = {};
        }

        bool GetMarbleTrackOffCourseMetrics(
            SDK::AMarble* marble,
            float& outPerpDistMeters,
            float& outBelowTrackMeters,
            float& outBelowRouteMinZMeters)
        {
            outPerpDistMeters = -1.0f;
            outBelowTrackMeters = 0.0f;
            outBelowRouteMinZMeters = -1000.0f;

            if (!MemoryHelpers::IsValidLiveUObject(marble))
                return false;

            const SDK::FVector marbleLoc = GetMarblePosFast(marble);
            if (!IsFiniteVec(marbleLoc))
                return false;

            if (g_TrackRoute.bInitialized && g_TrackRoute.Points.size() >= 2)
            {
                float alongCm = 0.0f;
                double perpSq = 1e30;
                SDK::FVector closestPt{ 0.0, 0.0, 0.0 };
                bool bProjected = false;

                auto hintIt = g_TrackRoute.MarbleHints.find(marble->Index);
                if (hintIt != g_TrackRoute.MarbleHints.end() &&
                    hintIt->second.MarblePtr == marble)
                {
                    const float winMin = (std::max)(0.0f, hintIt->second.LastDistCm - 4500.0f);
                    const float winMax = (std::min)(g_TrackRoute.TotalLengthCm, hintIt->second.LastDistCm + 6500.0f);
                    if (ProjectPointOntoPolyline(g_TrackRoute.Points, marbleLoc, true, winMin, winMax, alongCm, perpSq, &closestPt) &&
                        perpSq <= (2200.0 * 2200.0))
                    {
                        bProjected = true;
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
                        perpSq,
                        &closestPt);
                }

                if (bProjected && std::isfinite(perpSq) && perpSq >= 0.0)
                {
                    outPerpDistMeters = static_cast<float>(std::sqrt(perpSq) / 100.0);
                    outBelowTrackMeters = static_cast<float>((closestPt.Z - marbleLoc.Z) / 100.0);
                    if (g_TrackRoute.bHasMinRouteZ)
                    {
                        outBelowRouteMinZMeters = static_cast<float>((static_cast<double>(g_TrackRoute.MinRouteZ) - marbleLoc.Z) / 100.0);
                    }
                    return true;
                }
            }

            if (g_TrackRoute.bHasFallbackFinishPos && IsFiniteVec(g_TrackRoute.FallbackFinishPos))
            {
                outBelowRouteMinZMeters = static_cast<float>((g_TrackRoute.FallbackFinishPos.Z - marbleLoc.Z) / 100.0);
                return true;
            }

            return false;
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

                // Bots in FinishLine->PlayersFinished often carry a trailing numeric suffix (e.g. "BotName380")
                // while AMarble's display name is "BotName". Match prefix + pure digits so finished bots
                // are not double-counted in the active placement list.
                if (fn.size() > candidate.size() &&
                    EqualsIgnoreCase(fn.substr(0, candidate.size()), candidate))
                {
                    bool bAllDigits = true;
                    for (size_t k = candidate.size(); k < fn.size(); ++k)
                    {
                        if (!std::isdigit(static_cast<unsigned char>(fn[k])))
                        {
                            bAllDigits = false;
                            break;
                        }
                    }
                    if (bAllDigits)
                        return true;
                }
            }
            return false;
        };

        // 2. Collect all active (alive, unfinished) marbles and compute track distance remaining.
        std::vector<TrackPlacementEntry> activeEntries;
        std::unordered_set<SDK::AMarble*> seenMarbles;

        if (marbleClass)
        {
            SDK::UWorld* currentWorld = SDK::UWorld::GetWorld();
            ForEachLiveWorldActor(currentWorld, [&](SDK::AActor* actor)
            {
                if (!actor->IsA(marbleClass))
                    return;

                auto* marble = static_cast<SDK::AMarble*>(actor);
                if (seenMarbles.find(marble) != seenMarbles.end())
                    return;
                seenMarbles.insert(marble);

                if (IsMarbleInactiveOrGhost(marble))
                    return;

                if (finishedPtrs.find(marble) != finishedPtrs.end() || HasFinishedTag(marble))
                    return;

                std::string name = ExtractMarbleNameUtf8(marble);
                if (name.empty())
                    return;
                if (isNameAlreadyFinished(name))
                    return;

                TrackPlacementEntry e{};
                e.Name = std::move(name);
                e.Marble = marble;
                e.bFinished = false;

                const SDK::FVector vel = GetMarbleVelFast(marble);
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
            });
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

        // Periodically log custom remaining-track-distance Top 5 rankings for verification and diagnostics.
        if (snap.ActiveCount > 0 && !snap.Entries.empty() &&
            (g_TrackRoute.LastRankerLogTime == std::chrono::steady_clock::time_point{} ||
             (now - g_TrackRoute.LastRankerLogTime) >= std::chrono::seconds(5)))
        {
            g_TrackRoute.LastRankerLogTime = now;
            std::string topSummary;
            const size_t topN = (std::min)(snap.Entries.size(), static_cast<size_t>(5));
            for (size_t i = 0; i < topN; ++i)
            {
                if (i > 0)
                    topSummary += " | ";
                const TrackPlacementEntry& pe = snap.Entries[i];
                char buf[192]{};
                if (pe.bFinished)
                {
                    snprintf(buf, sizeof(buf), "#%d %s (FIN)", pe.Rank, pe.Name.c_str());
                }
                else if (pe.TrackDistanceLeftMeters >= 0.0f)
                {
                    if (pe.GapToAheadMeters >= 0.0f && i > 0)
                    {
                        snprintf(buf, sizeof(buf), "#%d %s (%.1fm left, +%.1fm, %.1fm/s)",
                            pe.Rank, pe.Name.c_str(), pe.TrackDistanceLeftMeters, pe.GapToAheadMeters, pe.SpeedMetersPerSec);
                    }
                    else
                    {
                        snprintf(buf, sizeof(buf), "#%d %s (%.1fm left, %.1fm/s)",
                            pe.Rank, pe.Name.c_str(), pe.TrackDistanceLeftMeters, pe.SpeedMetersPerSec);
                    }
                }
                else
                {
                    snprintf(buf, sizeof(buf), "#%d %s (n/a)", pe.Rank, pe.Name.c_str());
                }
                topSummary += buf;
            }
            Logger::Printf("[TrackRanker] Top%zu (source=%s, len=%.1fm, fin=%d, active=%d): %s\n",
                topN,
                TrackRouteSourceToString(snap.RouteSource),
                snap.TotalTrackLengthMeters,
                snap.FinishedCount,
                snap.ActiveCount,
                topSummary.c_str());
        }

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

        // Always use the custom remaining-track-distance placement ranker (never the in-game HUD leaderboard).
        InternalPlacementSnapshot snap{};
        if (!UpdateInternalPlacementList(&snap, false) || !snap.bValid || snap.Entries.empty())
            return liveResults;

        const size_t limit = (std::min)(snap.Entries.size(), static_cast<size_t>(maxPlayersToFetch));
        liveResults.reserve(limit);
        for (size_t i = 0; i < limit; ++i)
        {
            const TrackPlacementEntry& pe = snap.Entries[i];
            RaceResult result{};
            result.Rank = pe.Rank;
            result.bIsValid = true;
            result.PlayerName = pe.Name.empty() ? L"Unknown" : Utf8ToWide(pe.Name);
            liveResults.push_back(std::move(result));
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

        InternalPlacementSnapshot snap{};
        if (UpdateInternalPlacementList(&snap, false) && snap.bValid && !snap.Entries.empty())
        {
            for (const auto& entry : snap.Entries)
            {
                if (entry.bFinished && !entry.Name.empty())
                    return entry.Name;
            }
            if (!snap.Entries[0].Name.empty())
                return snap.Entries[0].Name;
        }

        SDK::AMarble* FirstPlaceMarble = FindMarbleAtInternalPlacement(1);
        std::string marbleName = ExtractMarbleNameUtf8(FirstPlaceMarble);
        if (!marbleName.empty())
            return marbleName;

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

        // Build/refresh the internal track-distance placement list (always used for live rankings; never the in-game leaderboard).
        UpdateInternalPlacementList(&outSnapshot.InternalPlacement, false);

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
