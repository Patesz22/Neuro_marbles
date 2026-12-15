#include "Gamemodes/Race/RaceCameraSelector.h"
#include "Gamemodes/Race/RaceInternal.h"
#include "Core/Config.h"
#include "Core/DynamicMemory.h"
#include "Core/Logging.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <mutex>
#include <random>
#include <unordered_map>
#include <utility>
#include <vector>

namespace Mode_Race
{
    namespace
    {
        struct MarbleSmartHistory
        {
            int lastRank = 0;
            int rankWindowRef = 0;
            std::chrono::steady_clock::time_point rankWindowRefTime{};
            float rankGainPer3s = 0.0f;

            float lastTrackLeftM = -1.0f;
            std::chrono::steady_clock::time_point lastProgressTime{};
            std::chrono::steady_clock::time_point voidFallSince{};
            bool bStalled = false;
            bool bVoidFalling = false;

            float totalScreenTimeSec = 0.0f;
            std::chrono::steady_clock::time_point lastShownAt{};
            std::chrono::steady_clock::time_point lastSeenAt{};
        };

        struct ModifierSpotlightEntry
        {
            std::string modifierKind;
            std::chrono::steady_clock::time_point appliedAt{};
            bool bSpotlightConsumed = false;
        };

        struct SmartSelectorConfig
        {
            bool bEnabled = true;
            float weightBattle = 1.60f;
            float weightPack = 1.35f;
            float weightClimber = 1.25f;
            float weightChatter = 1.15f;
            float weightNeuroMarble = 1.30f;
            float weightModifierSpotlight = 3.20f;
            float minDwellSec = 5.0f;
            float targetDwellSec = 12.0f;
            float switchHysteresis = 1.35f;
            float selectionTemperature = 1.35f;
        };

        struct SmartSelectorState
        {
            std::unordered_map<std::string, MarbleSmartHistory> history;
            std::string activeViewedKey;
            std::chrono::steady_clock::time_point lastHistoryUpdate{};

            std::mutex signalMutex;
            std::unordered_map<std::string, std::chrono::steady_clock::time_point> recentChatters;
            std::unordered_map<std::string, ModifierSpotlightEntry> recentModifiers;
            std::string selfCharacterNameLower;
        };

        SmartSelectorState g_SmartSel;

        std::string ToLowerTrimmed(const std::string& input)
        {
            size_t start = 0;
            while (start < input.size() && std::isspace(static_cast<unsigned char>(input[start])))
                ++start;
            size_t end = input.size();
            while (end > start && std::isspace(static_cast<unsigned char>(input[end - 1])))
                --end;

            std::string out;
            out.reserve(end - start);
            for (size_t i = start; i < end; ++i)
            {
                const unsigned char ch = static_cast<unsigned char>(input[i]);
                if (i == start && ch == '@')
                    continue;
                out.push_back(static_cast<char>(std::tolower(ch)));
            }
            return out;
        }

        bool ParseConfigBool(const char* key, bool defaultVal)
        {
            const std::string raw = ToLowerTrimmed(GetConfigString(key, defaultVal ? "true" : "false"));
            if (raw == "0" || raw == "false" || raw == "off" || raw == "no")
                return false;
            if (raw == "1" || raw == "true" || raw == "on" || raw == "yes")
                return true;
            return defaultVal;
        }

        SmartSelectorConfig LoadSmartSelectorConfig()
        {
            SmartSelectorConfig cfg{};
            cfg.bEnabled = ParseConfigBool("CameraSmartSwitchingEnabled", true);
            cfg.weightBattle = std::clamp(GetConfigFloat("CameraWeightBattle", 1.60f), 0.0f, 10.0f);
            cfg.weightPack = std::clamp(GetConfigFloat("CameraWeightPack", 1.35f), 0.0f, 10.0f);
            cfg.weightClimber = std::clamp(GetConfigFloat("CameraWeightClimber", 1.25f), 0.0f, 10.0f);
            cfg.weightChatter = std::clamp(GetConfigFloat("CameraWeightChatter", 1.15f), 0.0f, 10.0f);
            cfg.weightNeuroMarble = std::clamp(GetConfigFloat("CameraWeightNeuroMarble", 1.30f), 0.0f, 10.0f);
            cfg.weightModifierSpotlight = std::clamp(GetConfigFloat("CameraWeightModifierSpotlight", 3.20f), 0.0f, 15.0f);
            cfg.minDwellSec = std::clamp(static_cast<float>(GetConfigInt("CameraMinDwellMs", 5000)) / 1000.0f, 1.5f, 30.0f);
            cfg.targetDwellSec = std::clamp(static_cast<float>(GetConfigInt("CameraTargetDwellMs", 12000)) / 1000.0f, cfg.minDwellSec + 1.0f, 45.0f);
            cfg.switchHysteresis = std::clamp(GetConfigFloat("CameraSwitchHysteresis", 1.35f), 1.05f, 3.0f);
            cfg.selectionTemperature = std::clamp(GetConfigFloat("CameraSelectionTemperature", 1.35f), 0.5f, 5.0f);
            return cfg;
        }

        std::string MakeMarbleKey(const std::string& name, SDK::AMarble* marble)
        {
            std::string key = ToLowerTrimmed(name);
            if (!key.empty())
                return key;
            if (MemoryHelpers::IsValidLiveUObject(marble))
                return ToLowerTrimmed(marble->GetName());
            return {};
        }

        SDK::FVector GetMarbleVelocityFastLocal(SDK::AMarble* marble)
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

        float ComputeSpeedMps(const TrackPlacementEntry& entry)
        {
            if (entry.SpeedMetersPerSec >= 0.0f && std::isfinite(entry.SpeedMetersPerSec))
                return entry.SpeedMetersPerSec;

            if (MemoryHelpers::IsValidLiveUObject(entry.Marble))
            {
                const SDK::FVector vel = GetMarbleVelocityFastLocal(entry.Marble);
                const double spdSq = vel.X * vel.X + vel.Y * vel.Y + vel.Z * vel.Z;
                if (spdSq >= 0.0 && std::isfinite(spdSq))
                    return static_cast<float>(std::sqrt(spdSq) / 100.0);
            }
            return 0.0f;
        }

        float EstimateFinishEtaSec(float trackLeftM, float speedMps)
        {
            if (trackLeftM < 0.0f || !std::isfinite(trackLeftM))
                return 999.0f;
            if (!std::isfinite(speedMps) || speedMps < 5.0f)
                return 999.0f;
            return trackLeftM / speedMps;
        }

        struct ScoredCandidate
        {
            const TrackPlacementEntry* Entry = nullptr;
            std::string Key;
            float Weight = 0.0f;
            float Viability = 1.0f;
            float BattleScore = 0.0f;
            float PackScore = 0.0f;
            float ClimbScore = 0.0f;
            float StoryScore = 0.0f;
            float ChatterScore = 0.0f;
            float ModifierScore = 0.0f;
            float NeuroScore = 0.0f;
            bool bSightlineChecked = false;
            bool bSightlineClear = true;
            bool bHasFreshModifier = false;
            bool bIsSafeRunway = true;
        };

        std::string BuildReasonSummary(const ScoredCandidate& c)
        {
            std::vector<std::pair<float, const char*>> parts;
            parts.reserve(7);
            if (c.ModifierScore > 0.15f) parts.emplace_back(c.ModifierScore, "mod");
            if (c.BattleScore > 0.15f) parts.emplace_back(c.BattleScore, "battle");
            if (c.PackScore > 0.15f) parts.emplace_back(c.PackScore, "pack");
            if (c.ClimbScore > 0.15f) parts.emplace_back(c.ClimbScore, "climb");
            if (c.StoryScore > 0.15f) parts.emplace_back(c.StoryScore, "story");
            if (c.ChatterScore > 0.15f) parts.emplace_back(c.ChatterScore, "chat");
            if (c.NeuroScore > 0.15f) parts.emplace_back(c.NeuroScore, "self");

            std::sort(parts.begin(), parts.end(), [](const auto& a, const auto& b) {
                return a.first > b.first;
            });

            char head[32];
            std::snprintf(head, sizeof(head), "w=%.2f", c.Weight);
            std::string out(head);

            const size_t maxTags = (std::min)(parts.size(), static_cast<size_t>(3));
            if (maxTags > 0 || c.bSightlineChecked)
            {
                out += " [";
                bool bFirst = true;
                for (size_t i = 0; i < maxTags; ++i)
                {
                    char buf[32];
                    std::snprintf(buf, sizeof(buf), "%s=%.1f", parts[i].second, parts[i].first);
                    if (!bFirst) out += ", ";
                    out += buf;
                    bFirst = false;
                }
                if (c.bSightlineChecked)
                {
                    if (!bFirst) out += ", ";
                    out += c.bSightlineClear ? "clear" : "occ";
                }
                out += "]";
            }
            return out;
        }

        SmartMarblePick ToSmartPick(const ScoredCandidate& c)
        {
            SmartMarblePick pick{};
            if (c.Entry)
            {
                pick.Marble = c.Entry->Marble;
                pick.Name = c.Entry->Name;
                pick.Rank = c.Entry->Rank;
                pick.TrackDistanceLeftMeters = c.Entry->TrackDistanceLeftMeters;
            }
            pick.Weight = c.Weight;
            pick.bSightlineClear = c.bSightlineClear;
            pick.ReasonSummary = BuildReasonSummary(c);
            return pick;
        }

        void BuildScoredCandidates(
            const SmartSelectorContext& ctx,
            const SmartSelectorConfig& cfg,
            ESmartPickMode mode,
            bool bRequireSafeRunwayOnly,
            std::vector<ScoredCandidate>& outCandidates,
            float* outCurrentBaseWeight,
            bool* outCurrentStalled,
            ScoredCandidate* outFreshModifierSpotlight,
            ScoredCandidate* outLeadClimaxCandidate)
        {
            outCandidates.clear();
            if (outCurrentBaseWeight) *outCurrentBaseWeight = 0.0f;
            if (outCurrentStalled) *outCurrentStalled = false;

            if (!ctx.Placement || !ctx.Placement->bValid || ctx.Placement->Entries.empty())
                return;

            const auto& entries = ctx.Placement->Entries;
            const size_t totalEntries = entries.size();

            // Snapshot thread-safe external signals (chatters, Neuro modifiers, self name) once per evaluation.
            std::unordered_map<std::string, std::chrono::steady_clock::time_point> chattersSnap;
            std::unordered_map<std::string, ModifierSpotlightEntry> modifiersSnap;
            std::string selfNameLower;
            {
                std::lock_guard<std::mutex> lock(g_SmartSel.signalMutex);
                chattersSnap = g_SmartSel.recentChatters;
                modifiersSnap = g_SmartSel.recentModifiers;
                selfNameLower = g_SmartSel.selfCharacterNameLower;
            }

            // Collect indices of active unfinished entries (already ordered by TrackDistanceLeftMeters ascending!).
            std::vector<size_t> activeIdx;
            activeIdx.reserve(totalEntries);
            float leaderProgress = 0.0f;
            float leaderDistLeftM = -1.0f;
            float secondDistLeftM = -1.0f;
            for (size_t i = 0; i < totalEntries; ++i)
            {
                const auto& e = entries[i];
                if (e.bFinished || e.bEliminated || !MemoryHelpers::IsValidLiveUObject(e.Marble))
                    continue;
                if (ctx.IsMarbleValidForPick && !ctx.IsMarbleValidForPick(e.Marble))
                    continue;

                activeIdx.push_back(i);
                if (activeIdx.size() == 1)
                {
                    leaderProgress = std::clamp(e.TrackProgressNormalized, 0.0f, 1.0f);
                    leaderDistLeftM = e.TrackDistanceLeftMeters;
                }
                else if (activeIdx.size() == 2)
                {
                    secondDistLeftM = e.TrackDistanceLeftMeters;
                }
            }

            if (activeIdx.empty())
                return;

            const size_t nActive = activeIdx.size();
            const float leadGapM = (leaderDistLeftM >= 0.0f && secondDistLeftM >= 0.0f)
                ? (std::max)(0.0f, secondDistLeftM - leaderDistLeftM)
                : 999.0f;

            // O(N) sliding window over active entries for pack density (+/- 20m track distance) and neighbor gaps.
            std::vector<int> packCounts(nActive, 0);
            std::vector<float> minNeighborGaps(nActive, 999.0f);
            size_t leftPtr = 0;
            size_t rightPtr = 0;
            for (size_t a = 0; a < nActive; ++a)
            {
                const float distA = entries[activeIdx[a]].TrackDistanceLeftMeters;
                if (distA >= 0.0f)
                {
                    while (leftPtr < a)
                    {
                        const float dL = entries[activeIdx[leftPtr]].TrackDistanceLeftMeters;
                        if (dL >= 0.0f && (distA - dL) <= 20.0f)
                            break;
                        ++leftPtr;
                    }
                    if (rightPtr < a)
                        rightPtr = a;
                    while (rightPtr + 1 < nActive)
                    {
                        const float dR = entries[activeIdx[rightPtr + 1]].TrackDistanceLeftMeters;
                        if (dR < 0.0f || (dR - distA) > 20.0f)
                            break;
                        ++rightPtr;
                    }
                    packCounts[a] = static_cast<int>(rightPtr - leftPtr);

                    float gapAhead = 999.0f;
                    float gapBehind = 999.0f;
                    if (a > 0)
                    {
                        const float prevD = entries[activeIdx[a - 1]].TrackDistanceLeftMeters;
                        if (prevD >= 0.0f) gapAhead = (std::max)(0.0f, distA - prevD);
                    }
                    if (a + 1 < nActive)
                    {
                        const float nextD = entries[activeIdx[a + 1]].TrackDistanceLeftMeters;
                        if (nextD >= 0.0f) gapBehind = (std::max)(0.0f, nextD - distA);
                    }
                    minNeighborGaps[a] = (std::min)(gapAhead, gapBehind);
                }
            }

            // O(N) 25m track-bucket heat map (count of runway-safe marbles per bucket to boost hot mid-pack clusters).
            std::unordered_map<int, int> bucketCounts;
            int maxBucketCount = 1;
            for (size_t a = 0; a < nActive; ++a)
            {
                const float d = entries[activeIdx[a]].TrackDistanceLeftMeters;
                if (d >= 120.0f)
                {
                    const int bucket = static_cast<int>(d / 25.0f);
                    const int cnt = ++bucketCounts[bucket];
                    if (cnt > maxBucketCount)
                        maxBucketCount = cnt;
                }
            }

            const bool bPostFirstFinisher = (ctx.FinishedCount > 0);
            const bool bPreFinishClimax = (!bPostFirstFinisher && leaderProgress >= 0.75f);
            const bool bOpeningPhase = (!bPostFirstFinisher && leaderProgress < 0.22f);
            const bool bHasGroup = (ctx.GroupMinRank >= 1 && ctx.GroupMaxRank >= ctx.GroupMinRank);
            const int groupCenter = (ctx.CurrentRank >= 1)
                ? ctx.CurrentRank
                : (bHasGroup ? ((ctx.GroupMinRank + ctx.GroupMaxRank) / 2) : 1);
            const std::string curKey = MakeMarbleKey(ctx.CurrentMarbleName, ctx.CurrentMarble);

            outCandidates.reserve(nActive);
            float bestModifierWeight = -1.0f;
            float bestLeadClimaxWeight = -1.0f;

            for (size_t a = 0; a < nActive; ++a)
            {
                const TrackPlacementEntry& e = entries[activeIdx[a]];
                const std::string key = MakeMarbleKey(e.Name, e.Marble);
                const float speedMps = ComputeSpeedMps(e);
                const float distLeftM = e.TrackDistanceLeftMeters;
                const float etaSec = EstimateFinishEtaSec(distLeftM, speedMps);

                const MarbleSmartHistory* hist = nullptr;
                if (!key.empty())
                {
                    auto it = g_SmartSel.history.find(key);
                    if (it != g_SmartSel.history.end())
                        hist = &it->second;
                }

                // 1. Hard & Soft Viability Multiplier [0.0 .. 1.0].
                float viability = 1.0f;
                bool bSafeRunway = true;

                if (hist && hist->bVoidFalling)
                {
                    viability = 0.0f;
                    bSafeRunway = false;
                }

                const bool bIsLeadFinishClimaxMarble = (!bPostFirstFinisher && e.Rank >= 1 && e.Rank <= 5);
                if (viability > 0.0f && distLeftM >= 0.0f && !bIsLeadFinishClimaxMarble)
                {
                    if (distLeftM < 60.0f || etaSec < 2.5f)
                    {
                        viability *= 0.02f;
                        bSafeRunway = false;
                    }
                    else if (distLeftM < 150.0f || etaSec < 6.0f)
                    {
                        const float distFactor = std::clamp((distLeftM - 60.0f) / 90.0f, 0.0f, 1.0f);
                        const float etaFactor = std::clamp((etaSec - 2.5f) / 3.5f, 0.0f, 1.0f);
                        const float taper = (std::min)(distFactor, etaFactor);
                        viability *= (0.15f + 0.85f * taper);
                        bSafeRunway = (distLeftM >= 120.0f && etaSec >= 4.5f);
                    }
                }

                const bool bStalled = (hist && hist->bStalled) || (ctx.ElapsedRaceSec > 4.0f && speedMps < 1.2f);
                if (bStalled)
                {
                    viability *= 0.05f;
                }

                if (viability <= 0.0001f)
                    continue;

                // 2. Action & Cinematic Excitement Score.
                float battleScore = 0.0f;
                const float minGap = minNeighborGaps[a];
                if (minGap <= 8.0f)
                {
                    const float closeness = 1.0f - (minGap / 8.0f);
                    const float frontBoost = (e.Rank <= 10 && !bPostFirstFinisher) ? 1.45f : 1.0f;
                    battleScore = (0.35f + 0.65f * closeness) * frontBoost * cfg.weightBattle;
                }

                float packScore = 0.0f;
                const int neighbors = packCounts[a];
                if (neighbors >= 2)
                {
                    const float normPack = std::clamp(static_cast<float>(neighbors) / 14.0f, 0.0f, 1.0f);
                    float bucketBonus = 0.0f;
                    if (distLeftM >= 120.0f)
                    {
                        auto bIt = bucketCounts.find(static_cast<int>(distLeftM / 25.0f));
                        if (bIt != bucketCounts.end())
                        {
                            bucketBonus = 0.30f * (static_cast<float>(bIt->second) / static_cast<float>(maxBucketCount));
                        }
                    }
                    packScore = (normPack + bucketBonus) * cfg.weightPack;
                }

                float climbScore = 0.0f;
                if (hist && hist->rankGainPer3s > 1.5f)
                {
                    const float normClimb = std::clamp(hist->rankGainPer3s / 20.0f, 0.0f, 1.0f);
                    climbScore = normClimb * cfg.weightClimber;
                }

                const float flowBonus = std::clamp((speedMps - 3.0f) / 35.0f, 0.0f, 0.45f);

                // 3. Race-Phase & Story Score.
                float storyScore = 0.0f;
                if (bPreFinishClimax && e.Rank <= 5)
                {
                    const float topFactor = 1.0f - static_cast<float>(e.Rank - 1) * 0.16f;
                    const float battleMult = (leadGapM <= 15.0f) ? 1.45f : 1.0f;
                    storyScore = (1.60f * topFactor * battleMult);
                }
                else if (bPostFirstFinisher)
                {
                    // Shift spotlight away from finish-line bottleneck toward lively mid/back packs with plenty of runway.
                    if (bSafeRunway && distLeftM >= 150.0f)
                    {
                        const float runwayBonus = std::clamp((distLeftM - 150.0f) / 800.0f, 0.15f, 1.0f);
                        storyScore = 0.85f * runwayBonus;
                    }
                }
                else if (bOpeningPhase)
                {
                    if (e.Rank <= 30)
                        storyScore = 0.45f;
                }
                else
                {
                    if (e.Rank <= 5)
                        storyScore = 0.55f;
                    else if (e.Rank <= 15)
                        storyScore = 0.25f;
                }

                // 4. Audience & Neuro Integration Signals.
                float neuroScore = 0.0f;
                if (!selfNameLower.empty() && !key.empty() && key == selfNameLower)
                {
                    neuroScore = cfg.weightNeuroMarble;
                }

                float chatterScore = 0.0f;
                if (!key.empty() && !chattersSnap.empty())
                {
                    auto cIt = chattersSnap.find(key);
                    if (cIt != chattersSnap.end())
                    {
                        const float ageSec = std::chrono::duration<float>(ctx.Now - cIt->second).count();
                        if (ageSec >= 0.0f && ageSec <= 75.0f)
                        {
                            chatterScore = cfg.weightChatter * (1.0f - ageSec / 75.0f);
                        }
                    }
                }

                float modifierScore = 0.0f;
                bool bFreshModifier = false;
                if (!key.empty() && !modifiersSnap.empty())
                {
                    auto mIt = modifiersSnap.find(key);
                    if (mIt != modifiersSnap.end())
                    {
                        const float ageSec = std::chrono::duration<float>(ctx.Now - mIt->second.appliedAt).count();
                        if (ageSec >= 0.0f && ageSec <= 12.0f)
                        {
                            modifierScore = cfg.weightModifierSpotlight * (1.0f - 0.55f * (ageSec / 12.0f));
                            if (ageSec <= 3.0f && !mIt->second.bSpotlightConsumed)
                            {
                                bFreshModifier = true;
                            }
                        }
                    }
                }

                // 5. Freshness & Anti-Ping-Pong Multiplier.
                const bool bIsCurrent = (ctx.CurrentMarble != nullptr && e.Marble == ctx.CurrentMarble) ||
                    (!curKey.empty() && !key.empty() && key == curKey);

                float freshness = 1.0f;
                if (hist)
                {
                    if (!bIsCurrent && hist->lastShownAt != std::chrono::steady_clock::time_point{})
                    {
                        const float sinceShownSec = std::chrono::duration<float>(ctx.Now - hist->lastShownAt).count();
                        if (sinceShownSec >= 0.0f)
                        {
                            // Strong anti-ping-pong penalty (0.08x right after leaving, recovering over ~22s).
                            freshness *= (1.0f - 0.92f * std::exp(-sinceShownSec / 22.0f));
                        }
                    }
                    freshness *= 1.0f / (1.0f + 0.08f * hist->totalScreenTimeSec);
                }

                // 6. Placement-Group Affinity Multiplier.
                float groupMult = 1.0f;
                if (bHasGroup && e.Rank >= 1)
                {
                    const int rankDelta = std::abs(e.Rank - groupCenter);
                    const bool bInGroup = (e.Rank >= ctx.GroupMinRank && e.Rank <= ctx.GroupMaxRank);
                    if (mode == ESmartPickMode::OutsideGroupEscape)
                    {
                        if (e.Rank > ctx.GroupMaxRank)
                            groupMult = 1.65f; // Prefer further back on track (more runway!).
                        else if (!bInGroup)
                            groupMult = 1.35f;
                        else
                            groupMult = 0.20f;
                    }
                    else if (mode == ESmartPickMode::InGroupPreferred)
                    {
                        if (bInGroup && rankDelta <= ctx.NearMaxDelta)
                            groupMult = 1.30f;
                        else if (bInGroup)
                            groupMult = 1.05f;
                        else
                            groupMult = 0.65f;
                    }
                    else
                    {
                        if (bInGroup && rankDelta <= ctx.NearMaxDelta)
                            groupMult = 1.15f;
                        else if (bInGroup)
                            groupMult = 1.00f;
                        else
                            groupMult = 0.85f;
                    }
                }

                const float baseScore = 1.0f + battleScore + packScore + climbScore + flowBonus +
                    storyScore + neuroScore + chatterScore + modifierScore;
                const float finalWeight = viability * freshness * groupMult * baseScore;

                if (bIsCurrent)
                {
                    if (outCurrentBaseWeight) *outCurrentBaseWeight = finalWeight;
                    if (outCurrentStalled) *outCurrentStalled = bStalled;
                }

                if (e.Marble == ctx.ExcludeMarble)
                    continue;
                if (bRequireSafeRunwayOnly && !bSafeRunway)
                    continue;

                ScoredCandidate sc{};
                sc.Entry = &e;
                sc.Key = key;
                sc.Weight = finalWeight;
                sc.Viability = viability;
                sc.BattleScore = battleScore;
                sc.PackScore = packScore;
                sc.ClimbScore = climbScore;
                sc.StoryScore = storyScore;
                sc.ChatterScore = chatterScore;
                sc.ModifierScore = modifierScore;
                sc.NeuroScore = neuroScore;
                sc.bHasFreshModifier = bFreshModifier;
                sc.bIsSafeRunway = bSafeRunway;

                if (bFreshModifier && !bIsCurrent && sc.Weight > bestModifierWeight && outFreshModifierSpotlight)
                {
                    bestModifierWeight = sc.Weight;
                    *outFreshModifierSpotlight = sc;
                }

                if (bPreFinishClimax && e.Rank == 1 && distLeftM >= 0.0f && etaSec <= 5.0f &&
                    !bIsCurrent && sc.Weight > bestLeadClimaxWeight && outLeadClimaxCandidate)
                {
                    bestLeadClimaxWeight = sc.Weight;
                    *outLeadClimaxCandidate = sc;
                }

                outCandidates.push_back(std::move(sc));
            }
        }

        void ApplyTopKSightlinePass(
            const SmartSelectorContext& ctx,
            std::vector<ScoredCandidate>& candidates,
            size_t topK)
        {
            if (candidates.empty())
                return;

            const size_t k = (std::min)(topK, candidates.size());
            std::partial_sort(
                candidates.begin(),
                candidates.begin() + static_cast<std::ptrdiff_t>(k),
                candidates.end(),
                [](const ScoredCandidate& a, const ScoredCandidate& b) {
                    return a.Weight > b.Weight;
                });

            if (!ctx.IsSightlineClear)
                return;

            for (size_t i = 0; i < k; ++i)
            {
                if (!candidates[i].Entry || !MemoryHelpers::IsValidLiveUObject(candidates[i].Entry->Marble))
                    continue;

                const bool bClear = ctx.IsSightlineClear(candidates[i].Entry->Marble);
                candidates[i].bSightlineChecked = true;
                candidates[i].bSightlineClear = bClear;
                candidates[i].Weight *= bClear ? 1.15f : 0.35f;
            }

            std::sort(
                candidates.begin(),
                candidates.begin() + static_cast<std::ptrdiff_t>(k),
                [](const ScoredCandidate& a, const ScoredCandidate& b) {
                    return a.Weight > b.Weight;
                });
        }

        const ScoredCandidate* SampleTopKWeighted(
            const std::vector<ScoredCandidate>& sortedCandidates,
            size_t sampleK,
            float gamma)
        {
            if (sortedCandidates.empty())
                return nullptr;

            const size_t count = (std::min)(sampleK, sortedCandidates.size());
            if (count == 1)
                return &sortedCandidates[0];

            const float maxW = (std::max)(sortedCandidates[0].Weight, 0.0001f);
            std::vector<double> probs(count, 0.0);
            double sum = 0.0;
            for (size_t i = 0; i < count; ++i)
            {
                const double norm = std::clamp(static_cast<double>(sortedCandidates[i].Weight / maxW), 0.0, 1.0);
                const double p = std::pow(norm, static_cast<double>(gamma));
                probs[i] = p;
                sum += p;
            }

            if (!(sum > 0.0) || !std::isfinite(sum))
                return &sortedCandidates[0];

            static std::mt19937 rng{ std::random_device{}() };
            std::uniform_real_distribution<double> dist(0.0, sum);
            double r = dist(rng);
            for (size_t i = 0; i < count; ++i)
            {
                r -= probs[i];
                if (r <= 0.0)
                    return &sortedCandidates[i];
            }
            return &sortedCandidates[0];
        }
    }

    bool IsSmartCameraSwitchingEnabled()
    {
        return ParseConfigBool("CameraSmartSwitchingEnabled", true);
    }

    void ResetSmartCameraSelector()
    {
        g_SmartSel.history.clear();
        g_SmartSel.activeViewedKey.clear();
        g_SmartSel.lastHistoryUpdate = {};

        std::lock_guard<std::mutex> lock(g_SmartSel.signalMutex);
        g_SmartSel.recentModifiers.clear();
    }

    void NotifyCameraTwitchChatter(const std::string& username)
    {
        const std::string key = ToLowerTrimmed(username);
        if (key.empty())
            return;

        const auto now = std::chrono::steady_clock::now();
        std::lock_guard<std::mutex> lock(g_SmartSel.signalMutex);
        g_SmartSel.recentChatters[key] = now;

        if (g_SmartSel.recentChatters.size() > 256)
        {
            for (auto it = g_SmartSel.recentChatters.begin(); it != g_SmartSel.recentChatters.end(); )
            {
                if ((now - it->second) > std::chrono::seconds(120))
                    it = g_SmartSel.recentChatters.erase(it);
                else
                    ++it;
            }
        }
    }

    void NotifyCameraMarbleModified(const std::string& username, const char* modifierKind)
    {
        const std::string key = ToLowerTrimmed(username);
        if (key.empty())
            return;

        const auto now = std::chrono::steady_clock::now();
        std::lock_guard<std::mutex> lock(g_SmartSel.signalMutex);
        g_SmartSel.recentModifiers[key] = ModifierSpotlightEntry{
            modifierKind ? std::string(modifierKind) : std::string("mod"),
            now,
            false
        };
    }

    void SetCameraSelfCharacterName(const std::string& characterName)
    {
        std::lock_guard<std::mutex> lock(g_SmartSel.signalMutex);
        g_SmartSel.selfCharacterNameLower = ToLowerTrimmed(characterName);
    }

    void UpdateSmartCameraHistory(
        const InternalPlacementSnapshot& snapshot,
        SDK::AMarble* viewedMarble,
        const std::string& viewedName,
        float dtSec,
        const std::chrono::steady_clock::time_point& now)
    {
        const float clampedDt = std::clamp(dtSec, 0.0f, 1.0f);
        const std::string newViewedKey = MakeMarbleKey(viewedName, viewedMarble);

        // If we switched away from a previous marble, stamp its lastShownAt for anti-ping-pong decay.
        if (!g_SmartSel.activeViewedKey.empty() && g_SmartSel.activeViewedKey != newViewedKey)
        {
            auto prevIt = g_SmartSel.history.find(g_SmartSel.activeViewedKey);
            if (prevIt != g_SmartSel.history.end())
            {
                prevIt->second.lastShownAt = now;
            }
        }
        g_SmartSel.activeViewedKey = newViewedKey;

        if (!newViewedKey.empty())
        {
            auto& curHist = g_SmartSel.history[newViewedKey];
            curHist.totalScreenTimeSec += clampedDt;
            curHist.lastShownAt = now;
        }

        if (!snapshot.bValid || snapshot.Entries.empty())
            return;

        g_SmartSel.lastHistoryUpdate = now;

        for (const auto& entry : snapshot.Entries)
        {
            if (entry.bFinished || entry.bEliminated || !MemoryHelpers::IsValidLiveUObject(entry.Marble))
                continue;

            const std::string key = MakeMarbleKey(entry.Name, entry.Marble);
            if (key.empty())
                continue;

            auto& h = g_SmartSel.history[key];
            h.lastSeenAt = now;

            // Update 3-second rolling rank delta (climber / overtake momentum).
            if (h.rankWindowRef <= 0 || h.rankWindowRefTime == std::chrono::steady_clock::time_point{})
            {
                h.rankWindowRef = entry.Rank;
                h.rankWindowRefTime = now;
                h.rankGainPer3s = 0.0f;
            }
            else
            {
                const float refAgeSec = std::chrono::duration<float>(now - h.rankWindowRefTime).count();
                if (refAgeSec >= 0.4f)
                {
                    const float instantGainPer3s = static_cast<float>(h.rankWindowRef - entry.Rank) * (3.0f / (std::max)(refAgeSec, 1.0f));
                    h.rankGainPer3s = h.rankGainPer3s * 0.50f + instantGainPer3s * 0.50f;
                }
                if (refAgeSec >= 3.0f)
                {
                    h.rankWindowRef = entry.Rank;
                    h.rankWindowRefTime = now;
                }
            }
            h.lastRank = entry.Rank;

            // Update track-progress stall & void-fall detection.
            const float curLeftM = entry.TrackDistanceLeftMeters;
            bool bMadeProgress = false;
            if (curLeftM >= 0.0f)
            {
                if (h.lastTrackLeftM < 0.0f || (h.lastTrackLeftM - curLeftM) >= 2.0f)
                {
                    h.lastTrackLeftM = curLeftM;
                    h.lastProgressTime = now;
                    h.bStalled = false;
                    bMadeProgress = true;
                }
                else if (h.lastProgressTime != std::chrono::steady_clock::time_point{})
                {
                    const float stallSec = std::chrono::duration<float>(now - h.lastProgressTime).count();
                    h.bStalled = (stallSec >= 2.8f);
                }
                else
                {
                    h.lastProgressTime = now;
                }
            }

            const SDK::FVector vel = GetMarbleVelocityFastLocal(entry.Marble);
            const bool bFiniteVelZ = std::isfinite(vel.Z);
            bool bImmediateOffMapFall = false;
            if (bFiniteVelZ && vel.Z < -450.0)
            {
                float perpDistM = -1.0f;
                float belowTrackM = 0.0f;
                float belowRouteMinZM = -1000.0f;
                if (Internal::GetMarbleTrackOffCourseMetrics(entry.Marble, perpDistM, belowTrackM, belowRouteMinZM))
                {
                    if (belowRouteMinZM > 12.0f)
                    {
                        bImmediateOffMapFall = true;
                    }
                    else if (perpDistM >= 0.0f && vel.Z < -550.0 &&
                             ((belowTrackM > 10.0f && perpDistM > 14.0f) || perpDistM > 32.0f))
                    {
                        bImmediateOffMapFall = true;
                    }
                }
            }

            const bool bSteepPlunge = bFiniteVelZ && (vel.Z < -1200.0) && !bMadeProgress;
            if (bImmediateOffMapFall)
            {
                if (h.voidFallSince == std::chrono::steady_clock::time_point{})
                    h.voidFallSince = now;
                h.bVoidFalling = true;
            }
            else if (bSteepPlunge)
            {
                if (h.voidFallSince == std::chrono::steady_clock::time_point{})
                    h.voidFallSince = now;
                h.bVoidFalling = (std::chrono::duration<float>(now - h.voidFallSince).count() >= 0.55f);
            }
            else
            {
                h.voidFallSince = {};
                h.bVoidFalling = false;
            }
        }
    }

    bool SelectSmartWeightedMarble(
        const SmartSelectorContext& ctx,
        ESmartPickMode mode,
        SmartMarblePick& outPick,
        bool bRequireSafeRunwayOnly)
    {
        outPick = {};
        const SmartSelectorConfig cfg = LoadSmartSelectorConfig();
        if (!cfg.bEnabled)
            return false;

        std::vector<ScoredCandidate> candidates;
        BuildScoredCandidates(ctx, cfg, mode, bRequireSafeRunwayOnly, candidates, nullptr, nullptr, nullptr, nullptr);
        if (candidates.empty())
            return false;

        constexpr size_t kSightlineTopK = 8;
        ApplyTopKSightlinePass(ctx, candidates, kSightlineTopK);

        float gamma = cfg.selectionTemperature;
        size_t sampleK = 6;
        if (mode == ESmartPickMode::DramaSpotlight)
        {
            gamma = (std::max)(cfg.selectionTemperature * 1.85f, 2.5f);
            sampleK = 4;
        }
        else if (mode == ESmartPickMode::RandomWeighted)
        {
            gamma = std::clamp(cfg.selectionTemperature * 0.85f, 0.75f, 1.8f);
            sampleK = 8;
        }
        else if (mode == ESmartPickMode::OutsideGroupEscape)
        {
            gamma = (std::max)(cfg.selectionTemperature * 1.4f, 1.8f);
            sampleK = 5;
        }

        const ScoredCandidate* chosen = SampleTopKWeighted(candidates, sampleK, gamma);
        if (!chosen || !chosen->Entry || !MemoryHelpers::IsValidLiveUObject(chosen->Entry->Marble))
            return false;

        outPick = ToSmartPick(*chosen);
        return true;
    }

    SmartSwitchDecision EvaluateSmartProactiveSwitch(const SmartSelectorContext& ctx)
    {
        SmartSwitchDecision decision{};
        const SmartSelectorConfig cfg = LoadSmartSelectorConfig();
        if (!cfg.bEnabled || !ctx.Placement || !ctx.Placement->bValid)
            return decision;

        // Never interrupt a mid-flight camera transition.
        if (!ctx.bTransitionLockClear)
            return decision;

        std::vector<ScoredCandidate> candidates;
        float currentBaseWeight = 0.0f;
        bool bCurrentStalled = false;
        ScoredCandidate freshModifier{};
        ScoredCandidate leadClimax{};

        BuildScoredCandidates(
            ctx,
            cfg,
            ESmartPickMode::InGroupPreferred,
            false,
            candidates,
            &currentBaseWeight,
            &bCurrentStalled,
            &freshModifier,
            &leadClimax);

        if (candidates.empty())
            return decision;

        // Tier 1a: 1st-place climax battle (< 5s from finish before anyone has finished, and we're watching > #10).
        if (leadClimax.Entry && MemoryHelpers::IsValidLiveUObject(leadClimax.Entry->Marble) &&
            ctx.FinishedCount == 0 && (ctx.CurrentRank <= 0 || ctx.CurrentRank > 10) &&
            ctx.CurrentDwellSec >= 2.0f)
        {
            decision.bShouldSwitch = true;
            decision.Tier = ESmartSwitchTier::Tier1_StallOrClimax;
            decision.Pick = ToSmartPick(leadClimax);
            decision.ReasonTag = "smart:lead-climax";
            return decision;
        }

        // Tier 2: Fresh Neuro mass/size modifier spotlight (consumes spotlight once so it doesn't loop).
        if (freshModifier.Entry && MemoryHelpers::IsValidLiveUObject(freshModifier.Entry->Marble) &&
            ctx.bCooldownReady && freshModifier.bIsSafeRunway)
        {
            if (ctx.IsSightlineClear)
            {
                freshModifier.bSightlineChecked = true;
                freshModifier.bSightlineClear = ctx.IsSightlineClear(freshModifier.Entry->Marble);
                freshModifier.Weight *= freshModifier.bSightlineClear ? 1.15f : 0.35f;
            }
            {
                std::lock_guard<std::mutex> lock(g_SmartSel.signalMutex);
                auto it = g_SmartSel.recentModifiers.find(freshModifier.Key);
                if (it != g_SmartSel.recentModifiers.end())
                    it->second.bSpotlightConsumed = true;
            }
            decision.bShouldSwitch = true;
            decision.Tier = ESmartSwitchTier::Tier2_EventSpotlight;
            decision.Pick = ToSmartPick(freshModifier);
            decision.ReasonTag = "smart:modifier-spotlight";
            return decision;
        }

        // Tier 1b: Current marble has been stalled/stuck for >= 3.5s -> move to an exciting runway-safe marble.
        if (bCurrentStalled && ctx.CurrentDwellSec >= 3.5f)
        {
            ApplyTopKSightlinePass(ctx, candidates, 8);
            const ScoredCandidate* chosen = SampleTopKWeighted(candidates, 4, 2.2f);
            if (chosen && chosen->Entry && MemoryHelpers::IsValidLiveUObject(chosen->Entry->Marble) && chosen->bIsSafeRunway)
            {
                decision.bShouldSwitch = true;
                decision.Tier = ESmartSwitchTier::Tier1_StallOrClimax;
                decision.Pick = ToSmartPick(*chosen);
                decision.ReasonTag = "smart:stalled-escape";
                return decision;
            }
        }

        // Tier 3: Opportunistic smart switch (requires cooldown ready + min dwell + decisive hysteresis margin).
        if (!ctx.bCooldownReady || ctx.CurrentDwellSec < cfg.minDwellSec)
            return decision;

        ApplyTopKSightlinePass(ctx, candidates, 8);

        // Current marble gets a continuity/stickiness bonus that smoothly decays from 1.45x -> 1.0x over targetDwellSec.
        const float dwellFrac = std::clamp(
            (ctx.CurrentDwellSec - cfg.minDwellSec) / (std::max)(1.0f, cfg.targetDwellSec - cfg.minDwellSec),
            0.0f,
            1.0f);
        const float stickinessMult = 1.45f - 0.45f * dwellFrac;
        const float currentEffectiveWeight = (std::max)(currentBaseWeight, 0.25f) * stickinessMult;
        const float requiredChallengerWeight = currentEffectiveWeight * cfg.switchHysteresis;

        if (candidates[0].Weight >= requiredChallengerWeight && candidates[0].bIsSafeRunway)
        {
            // Sample from the top challengers that actually beat the hysteresis bar.
            std::vector<ScoredCandidate> qualified;
            qualified.reserve(5);
            for (size_t i = 0; i < (std::min)(candidates.size(), static_cast<size_t>(5)); ++i)
            {
                if (candidates[i].Weight >= requiredChallengerWeight && candidates[i].bIsSafeRunway)
                    qualified.push_back(candidates[i]);
            }
            const ScoredCandidate* chosen = SampleTopKWeighted(qualified, qualified.size(), (std::max)(cfg.selectionTemperature * 1.5f, 2.0f));
            if (chosen && chosen->Entry && MemoryHelpers::IsValidLiveUObject(chosen->Entry->Marble))
            {
                decision.bShouldSwitch = true;
                decision.Tier = ESmartSwitchTier::Tier3_Opportunistic;
                decision.Pick = ToSmartPick(*chosen);
                decision.ReasonTag = "smart:action-cut";
                return decision;
            }
        }

        return decision;
    }
}
