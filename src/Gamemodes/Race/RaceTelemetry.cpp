#include "Gamemodes/Race/RaceInternal.h"
#include <algorithm>
#include <cmath>
#include <cwchar>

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

        constexpr int kMaxTopRacers = 5;
        std::vector<SDK::FVector> racerPositions;
        std::vector<bool> racerHasPosition;

        if (RaceWidget &&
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

        // Compute spatial gaps between consecutive top racers
        for (size_t i = 1; i < outSnapshot.TopRacers.size(); ++i)
        {
            if (racerHasPosition[i - 1] && racerHasPosition[i])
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
        if (outSnapshot.TopRacers.size() >= 3 && racerHasPosition[0] && racerHasPosition[2])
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

        // Spectated marble info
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

        // Self (Neuro) marble status: check ActiveCharacterName first, then broadcaster PlayerState if in game
        auto tryResolveSelfName = [&](const std::string& candidate) -> bool
        {
            if (candidate.empty())
                return false;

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
