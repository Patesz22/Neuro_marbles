#include "Gamemodes/Race/RaceInternal.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cwchar>

namespace Mode_Race
{
    namespace
    {
        Internal::CachedUObject<SDK::AMarbleRaceHUDY2> g_CachedHUD;
        Internal::CachedUObject<SDK::UTopRacePositionsWidgetY2> g_CachedTopPositionsHUD;
        Internal::CachedUObject<SDK::URaceResultsWidgetY2> g_CachedResultsWidget;
        Internal::CachedUObject<SDK::AFinishLine> g_CachedFinishLine;
        int g_ResultsScrollIndex = 0;
    }

    namespace Internal
    {
        int& GetResultsScrollIndexRef()
        {
            return g_ResultsScrollIndex;
        }

        SDK::APlayerController* GetLocalPlayerController()
        {
            SDK::UClass* pcClass = SDK::APlayerController::StaticClass();
            if (!pcClass)
                return nullptr;

            SDK::UWorld* World = SDK::UWorld::GetWorld();
            int32_t d = 0;
            float df = 0.0f;
            if (World && MemoryHelpers::SafeRead4Bytes(reinterpret_cast<uintptr_t>(World), &d, &df))
            {
                SDK::UGameInstance* GameInstance = World->OwningGameInstance;
                if (MemoryHelpers::IsValidLiveUObject(GameInstance))
                {
                    if (GameInstance->LocalPlayers.Num() > 0)
                    {
                        SDK::ULocalPlayer* LocalPlayer = GameInstance->LocalPlayers[0];
                        if (MemoryHelpers::IsValidLiveUObject(LocalPlayer))
                        {
                            SDK::APlayerController* PC = LocalPlayer->PlayerController;
                            if (MemoryHelpers::IsValidLiveUObject(PC) && PC->IsA(pcClass))
                            {
                                return PC;
                            }
                        }
                    }
                }
            }

            if (!SDK::UObject::GObjects)
                return nullptr;

            const int initialCount = SDK::UObject::GObjects->Num();
            for (int i = initialCount - 1; i >= 0; --i)
            {
                if (i >= SDK::UObject::GObjects->Num())
                    break;

                SDK::UObject* Obj = SDK::UObject::GObjects->GetByIndex(i);
                if (!MemoryHelpers::IsValidLiveUObject(Obj))
                    continue;

                if (Obj->IsA(pcClass))
                {
                    return static_cast<SDK::APlayerController*>(Obj);
                }
            }

            return nullptr;
        }

        SDK::AMarbleRaceHUDY2* GetActiveMarbleHUD()
        {
            SDK::UClass* hudClass = SDK::AMarbleRaceHUDY2::StaticClass();
            if (!hudClass)
                return nullptr;

            if (SDK::APlayerController* PC = GetLocalPlayerController())
            {
                SDK::AHUD* Hud = PC->MyHUD;
                if (MemoryHelpers::IsValidLiveUObject(Hud) && Hud->IsA(hudClass))
                {
                    auto* MarbleHud = static_cast<SDK::AMarbleRaceHUDY2*>(Hud);
                    g_CachedHUD.Store(MarbleHud);
                    return MarbleHud;
                }
            }

            if (SDK::AMarbleRaceHUDY2* Cached = g_CachedHUD.GetIfValid())
            {
                return Cached;
            }

            if (!SDK::UObject::GObjects)
                return nullptr;

            const int initialCount = SDK::UObject::GObjects->Num();
            for (int i = initialCount - 1; i >= 0; --i)
            {
                if (i >= SDK::UObject::GObjects->Num())
                    break;

                SDK::UObject* Obj = SDK::UObject::GObjects->GetByIndex(i);
                if (!MemoryHelpers::IsValidLiveUObject(Obj))
                    continue;

                if (!Obj->IsA(hudClass))
                    continue;

                std::string objName = Obj->GetName();
                if (objName.find("TRASH") != std::string::npos ||
                    objName.find("Default__") != std::string::npos ||
                    objName.find("REINST") != std::string::npos)
                {
                    continue;
                }

                auto* HUD = static_cast<SDK::AMarbleRaceHUDY2*>(Obj);
                g_CachedHUD.Store(HUD);
                return HUD;
            }

            return nullptr;
        }

        SDK::URaceResultsWidgetY2* GetActiveRaceResultsWidget()
        {
            if (SDK::URaceResultsWidgetY2* Cached = g_CachedResultsWidget.GetIfValid())
            {
                if (MemoryHelpers::IsValidLiveUObject(Cached->RaceResultsListView))
                {
                    return Cached;
                }
                g_CachedResultsWidget.Reset();
            }

            if (!SDK::UObject::GObjects)
                return nullptr;

            SDK::UClass* resultsClass = SDK::URaceResultsWidgetY2::StaticClass();
            if (!resultsClass)
                return nullptr;

            const int initialCount = SDK::UObject::GObjects->Num();
            for (int i = initialCount - 1; i >= 0; --i)
            {
                if (i >= SDK::UObject::GObjects->Num())
                    break;

                SDK::UObject* Obj = SDK::UObject::GObjects->GetByIndex(i);
                if (!MemoryHelpers::IsValidLiveUObject(Obj))
                    continue;

                if (!Obj->IsA(resultsClass))
                    continue;

                if (Obj->GetFullName().find("Transient") != std::string::npos)
                {
                    auto* resultsWidget = static_cast<SDK::URaceResultsWidgetY2*>(Obj);
                    if (MemoryHelpers::IsValidLiveUObject(resultsWidget->RaceResultsListView))
                    {
                        g_CachedResultsWidget.Store(resultsWidget);
                        return resultsWidget;
                    }
                }
            }

            return nullptr;
        }

        SDK::UTopRacePositionsWidgetY2* GetActiveTopPositionsHUD()
        {
            if (SDK::UTopRacePositionsWidgetY2* Cached = g_CachedTopPositionsHUD.GetIfValid())
            {
                if (MemoryHelpers::IsValidLiveUObject(Cached->PositionsPanel))
                {
                    return Cached;
                }
                g_CachedTopPositionsHUD.Reset();
            }

            if (!SDK::UObject::GObjects)
                return nullptr;

            SDK::UClass* topPosClass = SDK::UTopRacePositionsWidgetY2::StaticClass();
            if (!topPosClass)
                return nullptr;

            const int initialCount = SDK::UObject::GObjects->Num();
            for (int i = initialCount - 1; i >= 0; --i)
            {
                if (i >= SDK::UObject::GObjects->Num())
                    break;

                SDK::UObject* Obj = SDK::UObject::GObjects->GetByIndex(i);
                if (!MemoryHelpers::IsValidLiveUObject(Obj))
                    continue;

                if (!Obj->IsA(topPosClass))
                    continue;

                if (Obj->GetFullName().find("Transient") != std::string::npos)
                {
                    auto* TopPositionsHUD = static_cast<SDK::UTopRacePositionsWidgetY2*>(Obj);
                    if (MemoryHelpers::IsValidLiveUObject(TopPositionsHUD->PositionsPanel))
                    {
                        g_CachedTopPositionsHUD.Store(TopPositionsHUD);
                        return TopPositionsHUD;
                    }
                }
            }

            return nullptr;
        }

        std::string TrimAsciiWhitespace(std::string text)
        {
            const auto first = text.find_first_not_of(" \t\r\n");
            if (first == std::string::npos)
                return "";
            const auto last = text.find_last_not_of(" \t\r\n");
            return text.substr(first, last - first + 1);
        }

        bool EqualsIgnoreCase(const std::string& a, const std::string& b)
        {
            if (a.size() != b.size())
                return false;
            for (size_t i = 0; i < a.size(); ++i)
            {
                if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i])))
                    return false;
            }
            return true;
        }

        std::string ExtractMarbleNameUtf8(SDK::AMarble* Marble)
        {
            if (!MemoryHelpers::IsValidLiveUObject(Marble))
                return "";

            SDK::UClass* marbleClass = SDK::AMarble::StaticClass();
            if (marbleClass && !Marble->IsA(marbleClass))
                return "";

            if (MemoryHelpers::IsValidLiveUObject(Marble->PlayerState))
            {
                SDK::FString fName = Marble->PlayerState->GetPlayerName();
                std::string cleanName = CleanPlayerNameUtf8(fName.ToWString());
                if (!cleanName.empty())
                    return cleanName;
            }

            if (Marble->_Username.IsValid())
            {
                std::string cleanName = CleanPlayerNameUtf8(Marble->_Username.ToWString());
                if (!cleanName.empty())
                    return cleanName;
            }

            if (Marble->_Displayname.IsValid())
            {
                std::string cleanName = CleanPlayerNameUtf8(Marble->_Displayname.ToWString());
                if (!cleanName.empty())
                    return cleanName;
            }

            return "";
        }

        std::string GetWidgetTextUtf8(SDK::UTextBlock* textBlock)
        {
            if (!MemoryHelpers::IsValidLiveUObject(textBlock))
                return "";

            SDK::UClass* textBlockClass = SDK::UTextBlock::StaticClass();
            if (textBlockClass && !textBlock->IsA(textBlockClass))
                return "";

            SDK::FText rawFText = textBlock->GetText();
            SDK::FString str = SDK::UKismetTextLibrary::Conv_TextToString(rawFText);
            return TrimAsciiWhitespace(WideToUtf8(str.ToWString()));
        }

        int ParseRankNumber(const std::string& rankText, int fallbackRank)
        {
            int value = 0;
            bool bFoundDigit = false;
            for (unsigned char c : rankText)
            {
                if (std::isdigit(c))
                {
                    bFoundDigit = true;
                    value = value * 10 + (c - '0');
                    if (value > 10000)
                        return fallbackRank;
                }
                else if (bFoundDigit)
                {
                    break;
                }
            }
            return (bFoundDigit && value > 0) ? value : fallbackRank;
        }

        bool IsWidgetEffectivelyVisible(SDK::UWidget* widget)
        {
            if (!MemoryHelpers::IsValidLiveUObject(widget))
                return false;
            if (!widget->IsVisible())
                return false;

            SDK::UPanelWidget* parent = widget->GetParent();
            for (int depth = 0; depth < 16 && MemoryHelpers::IsValidLiveUObject(parent); ++depth)
            {
                if (!parent->IsVisible())
                    return false;
                parent = parent->GetParent();
            }

            return widget->IsRendered();
        }

        std::string FormatSecondsClean(float seconds)
        {
            if (seconds <= 0.0f || !std::isfinite(seconds) || seconds >= 86400.0f)
                return "";

            char buf[64];
            if (seconds >= 60.0f)
            {
                const int mins = static_cast<int>(seconds / 60.0f);
                const float rem = seconds - static_cast<float>(mins * 60);
                snprintf(buf, sizeof(buf), "%dm %.2fs", mins, rem);
            }
            else
            {
                snprintf(buf, sizeof(buf), "%.2fs", seconds);
            }
            return std::string(buf);
        }

        SDK::AMarbleRaceGameState* GetActiveRaceGameState(SDK::AMarbleRaceGameMode* GameMode)
        {
            SDK::UClass* raceStateClass = SDK::AMarbleRaceGameState::StaticClass();
            if (!raceStateClass)
                return nullptr;

            if (MemoryHelpers::IsValidLiveUObject(GameMode) &&
                MemoryHelpers::IsValidLiveUObject(GameMode->MarbleRaceGameState) &&
                GameMode->MarbleRaceGameState->IsA(raceStateClass))
            {
                return GameMode->MarbleRaceGameState;
            }

            SDK::UWorld* World = SDK::UWorld::GetWorld();
            int32_t d = 0;
            float df = 0.0f;
            if (World && MemoryHelpers::SafeRead4Bytes(reinterpret_cast<uintptr_t>(World), &d, &df))
            {
                SDK::AGameStateBase* GS = World->GameState;
                if (MemoryHelpers::IsValidLiveUObject(GS) && GS->IsA(raceStateClass))
                {
                    return static_cast<SDK::AMarbleRaceGameState*>(GS);
                }
            }

            return nullptr;
        }

        SDK::AFinishLine* GetFinishLineActor(SDK::AMarbleRaceGameMode* GameMode, SDK::AMarbleRaceGameState* GameState)
        {
            SDK::UClass* finishClass = SDK::AFinishLine::StaticClass();

            if (MemoryHelpers::IsValidLiveUObject(GameMode) &&
                MemoryHelpers::IsValidLiveUObject(GameMode->FinishLine) &&
                (!finishClass || GameMode->FinishLine->IsA(finishClass)))
            {
                g_CachedFinishLine.Store(GameMode->FinishLine);
                return GameMode->FinishLine;
            }

            if (MemoryHelpers::IsValidLiveUObject(GameState) &&
                MemoryHelpers::IsValidLiveUObject(GameState->FinishLine) &&
                (!finishClass || GameState->FinishLine->IsA(finishClass)))
            {
                g_CachedFinishLine.Store(GameState->FinishLine);
                return GameState->FinishLine;
            }

            if (SDK::AFinishLine* cached = g_CachedFinishLine.GetIfValid())
            {
                return cached;
            }

            if (MemoryHelpers::IsValidLiveUObject(GameMode))
            {
                SDK::AFinishLine* found = GameMode->FindFinishLineActor();
                if (MemoryHelpers::IsValidLiveUObject(found) && (!finishClass || found->IsA(finishClass)))
                {
                    g_CachedFinishLine.Store(found);
                    return found;
                }
            }

            return nullptr;
        }

        std::string ResolveRaceMapName(SDK::AMarbleRaceGameMode* GameMode, SDK::AMarbleRaceGameState* GameState, SDK::AMarbleRaceHUDY2* HUD)
        {
            if (MemoryHelpers::IsValidLiveUObject(GameMode) && GameMode->MyMapDisplayName.IsValid())
            {
                std::string name = TrimAsciiWhitespace(WideToUtf8(GameMode->MyMapDisplayName.ToWString()));
                if (!name.empty())
                    return name;
            }

            if (MemoryHelpers::IsValidLiveUObject(GameState) && GameState->LocalTrackData._MapName.IsValid())
            {
                std::string name = TrimAsciiWhitespace(WideToUtf8(GameState->LocalTrackData._MapName.ToWString()));
                if (!name.empty())
                    return name;
            }

            if (MemoryHelpers::IsValidLiveUObject(HUD) &&
                MemoryHelpers::IsValidLiveUObject(HUD->MarbleRaceWidget) &&
                MemoryHelpers::IsValidLiveUObject(HUD->MarbleRaceWidget->HeaderWidget))
            {
                std::string name = GetWidgetTextUtf8(HUD->MarbleRaceWidget->HeaderWidget->MapNameTextBlock);
                if (!name.empty())
                    return name;
            }

            return "";
        }

        std::string ResolveTrackRecordSummary(SDK::AMarbleRaceGameState* GameState, SDK::AMarbleRaceHUDY2* HUD)
        {
            if (MemoryHelpers::IsValidLiveUObject(GameState))
            {
                if (GameState->MapRecord.record.best_time > 0.0f)
                {
                    std::string formatted = FormatSecondsClean(GameState->MapRecord.record.best_time);
                    if (!formatted.empty())
                    {
                        std::string holder = GameState->MapRecord.record.best_user_displayname.IsValid()
                            ? CleanPlayerNameUtf8(GameState->MapRecord.record.best_user_displayname.ToWString())
                            : "";
                        return holder.empty()
                            ? ("World record: " + formatted)
                            : ("World record: " + formatted + " by " + holder);
                    }
                }

                if (GameState->LocalTrackData._TrackRecord._RecordTimeSeconds > 0.0f)
                {
                    std::string formatted = FormatSecondsClean(GameState->LocalTrackData._TrackRecord._RecordTimeSeconds);
                    if (!formatted.empty())
                    {
                        std::string holder = GameState->LocalTrackData._TrackRecord._Displayname.IsValid()
                            ? CleanPlayerNameUtf8(GameState->LocalTrackData._TrackRecord._Displayname.ToWString())
                            : "";
                        return holder.empty()
                            ? ("Local record: " + formatted)
                            : ("Local record: " + formatted + " by " + holder);
                    }
                }
            }

            if (MemoryHelpers::IsValidLiveUObject(HUD) &&
                MemoryHelpers::IsValidLiveUObject(HUD->MarbleRaceWidget) &&
                MemoryHelpers::IsValidLiveUObject(HUD->MarbleRaceWidget->HeaderWidget))
            {
                SDK::URaceHeaderWidgetY2* header = HUD->MarbleRaceWidget->HeaderWidget;
                if (IsWidgetEffectivelyVisible(header->WorldRecordTextBlock))
                {
                    std::string wr = GetWidgetTextUtf8(header->WorldRecordTextBlock);
                    if (!wr.empty())
                        return "World record: " + wr;
                }
                if (IsWidgetEffectivelyVisible(header->LocalRecordTextBlock))
                {
                    std::string lr = GetWidgetTextUtf8(header->LocalRecordTextBlock);
                    if (!lr.empty())
                        return "Local record: " + lr;
                }
            }

            return "";
        }

        SDK::AMarble* FindMarbleByNameSafe(SDK::AMarbleRaceGameMode* GameMode, const std::string& utf8Name)
        {
            if (!MemoryHelpers::IsValidLiveUObject(GameMode) || utf8Name.empty())
                return nullptr;

            std::wstring wName = Utf8ToWide(utf8Name);
            if (wName.empty())
                return nullptr;

            SDK::AMarble* marble = GameMode->FindMarble(SDK::FString(wName.c_str()));
            if (!MemoryHelpers::IsValidLiveUObject(marble))
                return nullptr;

            SDK::UClass* marbleClass = SDK::AMarble::StaticClass();
            if (marbleClass && !marble->IsA(marbleClass))
                return nullptr;

            return marble;
        }

        void PopulateRacerActorData(
            SDK::AMarble* Marble,
            const SDK::FVector& finishPos,
            bool bHasFinishPos,
            LiveRacerInfo& outInfo,
            SDK::FVector& outActorPos)
        {
            if (!MemoryHelpers::IsValidLiveUObject(Marble))
                return;

            SDK::UClass* marbleClass = SDK::AMarble::StaticClass();
            if (marbleClass && !Marble->IsA(marbleClass))
                return;

            outInfo.bHasActor = true;
            outInfo.Health = Marble->CurrentHealth;
            outInfo.MaxHealth = Marble->MaxHealth;

            const SDK::FVector vel = Marble->GetVelocity();
            const double speedCmSq = vel.X * vel.X + vel.Y * vel.Y + vel.Z * vel.Z;
            if (speedCmSq >= 0.0 && std::isfinite(speedCmSq))
            {
                outInfo.SpeedMetersPerSec = static_cast<float>(std::sqrt(speedCmSq) / 100.0);
            }

            outActorPos = Marble->K2_GetActorLocation();

            float trackDistMeters = -1.0f;
            if (GetInternalTrackDistanceLeftMeters(Marble, trackDistMeters) && trackDistMeters >= 0.0f)
            {
                outInfo.DistanceToFinishMeters = trackDistMeters;
            }
            else if (bHasFinishPos)
            {
                const double dx = outActorPos.X - finishPos.X;
                const double dy = outActorPos.Y - finishPos.Y;
                const double dz = outActorPos.Z - finishPos.Z;
                const double distSq = dx * dx + dy * dy + dz * dz;
                if (distSq >= 0.0 && std::isfinite(distSq))
                {
                    outInfo.DistanceToFinishMeters = static_cast<float>(std::sqrt(distSq) / 100.0);
                }
            }

            SDK::UClass* lapsMarbleClass = SDK::AMarbleLapsMarble::StaticClass();
            if (lapsMarbleClass && Marble->IsA(lapsMarbleClass))
            {
                auto* lapsMarble = static_cast<SDK::AMarbleLapsMarble*>(Marble);
                outInfo.bIsLapsMarble = true;
                outInfo.Lap = lapsMarble->Lap;
                outInfo.Checkpoint = lapsMarble->Checkpoint;
            }
        }

        SDK::URaceWinnerWidgetY2* FindVisibleRaceWinnerWidget()
        {
            SDK::AMarbleRaceHUDY2* HUD = GetActiveMarbleHUD();
            if (MemoryHelpers::IsValidLiveUObject(HUD) &&
                MemoryHelpers::IsValidLiveUObject(HUD->MarbleRaceWidget) &&
                IsWidgetEffectivelyVisible(HUD->MarbleRaceWidget->RaceWinnerWidget))
            {
                return HUD->MarbleRaceWidget->RaceWinnerWidget;
            }

            if (!SDK::UObject::GObjects)
                return nullptr;

            SDK::UClass* winnerClass = SDK::URaceWinnerWidgetY2::StaticClass();
            if (!winnerClass)
                return nullptr;

            const int initialCount = SDK::UObject::GObjects->Num();
            for (int i = initialCount - 1; i >= 0; --i)
            {
                if (i >= SDK::UObject::GObjects->Num())
                    break;

                SDK::UObject* Obj = SDK::UObject::GObjects->GetByIndex(i);
                if (!MemoryHelpers::IsValidLiveUObject(Obj) || !Obj->IsA(winnerClass))
                    continue;

                auto* candidate = static_cast<SDK::URaceWinnerWidgetY2*>(Obj);
                if (IsWidgetEffectivelyVisible(candidate))
                {
                    return candidate;
                }
            }

            return nullptr;
        }
    }

    using namespace Internal;

    void ResetCachedRacePointers()
    {
        g_CachedHUD.Reset();
        g_CachedTopPositionsHUD.Reset();
        g_CachedResultsWidget.Reset();
        g_CachedFinishLine.Reset();
        g_ResultsScrollIndex = 0;
        ResetSurvivalGraceCache();
        ResetCachedWinnerSnapshot();
        ResetTrackPlacementCache();
        ResetCinematicCameraState();
    }

    SDK::AMarbleRaceGameMode* GetMarbleGameMode()
    {
        SDK::UClass* raceModeClass = SDK::AMarbleRaceGameMode::StaticClass();
        if (!raceModeClass)
            return nullptr;

        int32_t d = 0;
        float df = 0.0f;

        // Fast-path via UWorld -> AuthorityGameMode
        SDK::UWorld* World = SDK::UWorld::GetWorld();
        if (World && MemoryHelpers::SafeRead4Bytes(reinterpret_cast<uintptr_t>(World), &d, &df))
        {
            SDK::AGameModeBase* CurrentGameMode = World->AuthorityGameMode;
            if (MemoryHelpers::IsValidLiveUObject(CurrentGameMode))
            {
                if (CurrentGameMode->IsA(raceModeClass))
                {
                    return static_cast<SDK::AMarbleRaceGameMode*>(CurrentGameMode);
                }
                // World already has a non-race AuthorityGameMode (e.g., main menu); skip scanning GObjects
                return nullptr;
            }
        }

        if (!SDK::UObject::GObjects)
            return nullptr;

        // Fallback: scan backwards for the active GameMode
        const int initialCount = SDK::UObject::GObjects->Num();
        for (int i = initialCount - 1; i >= 0; --i)
        {
            if (i >= SDK::UObject::GObjects->Num())
                break;

            SDK::UObject* Obj = SDK::UObject::GObjects->GetByIndex(i);
            if (!MemoryHelpers::IsValidLiveUObject(Obj))
                continue;

            if (Obj->IsA(raceModeClass))
            {
                return static_cast<SDK::AMarbleRaceGameMode*>(Obj);
            }
        }
        return nullptr;
    }


    bool IsRaceJoinable()
    {
        SDK::AMarbleRaceGameMode* GameMode = GetMarbleGameMode();
        return GameMode ? GameMode->bCanJoinRace : false;
    }

    std::string GetRaceModeJoinInfo()
    {
        SDK::AMarbleRaceGameMode* GameMode = GetMarbleGameMode();
        if (!GameMode)
            return "";

        SDK::UClass* survivalModeClass = SDK::AProceduralSurvivalGameMode::StaticClass();
        if (survivalModeClass && GameMode->IsA(survivalModeClass))
        {
            return " (Procedural Survival)";
        }

        if (GameMode->IsA(SDK::AMarbleLapsRaceGameMode::StaticClass()))
        {
            auto* LapsMode = static_cast<SDK::AMarbleLapsRaceGameMode*>(GameMode);
            if (LapsMode->RequiredLaps > 0)
            {
                return " (Laps mode: " + std::to_string(LapsMode->RequiredLaps) + " laps)";
            }
            return " (Laps mode)";
        }

        if (GameMode->IsA(SDK::ACustomMapRaceGameMode::StaticClass()))
        {
            return " (Community map)";
        }

        return "";
    }

    std::string GetRaceLobbyContextInfo()
    {
        SDK::AMarbleRaceGameMode* GameMode = GetMarbleGameMode();
        if (!GameMode)
            return "";

        SDK::AMarbleRaceGameState* GameState = GetActiveRaceGameState(GameMode);
        SDK::AMarbleRaceHUDY2* HUD = GetActiveMarbleHUD();

        std::vector<std::string> parts;

        std::string mapName = ResolveRaceMapName(GameMode, GameState, HUD);
        if (!mapName.empty())
        {
            parts.push_back("Map: " + mapName);
        }

        SDK::UClass* survivalModeClass = SDK::AProceduralSurvivalGameMode::StaticClass();
        if (survivalModeClass && GameMode->IsA(survivalModeClass))
        {
            parts.push_back("Mode: Procedural Survival (endless collapsing track, last marble standing)");
        }
        else if (GameMode->IsA(SDK::AMarbleLapsRaceGameMode::StaticClass()))
        {
            auto* LapsMode = static_cast<SDK::AMarbleLapsRaceGameMode*>(GameMode);
            if (LapsMode->RequiredLaps > 0)
                parts.push_back("Mode: Laps (" + std::to_string(LapsMode->RequiredLaps) + " laps)");
            else
                parts.push_back("Mode: Laps");
        }
        else if (GameMode->IsA(SDK::ACustomMapRaceGameMode::StaticClass()))
        {
            parts.push_back("Mode: Community map");
        }
        else
        {
            parts.push_back("Mode: Standard Race");
        }

        if (GameMode->bWeightModeEnabled)
        {
            parts.push_back("Weight mode enabled");
        }

        if (GameMode->MaxPlayers > 0)
        {
            parts.push_back("Max players: " + std::to_string(GameMode->MaxPlayers));
        }

        std::string recordSummary = ResolveTrackRecordSummary(GameState, HUD);
        if (!recordSummary.empty())
        {
            parts.push_back(recordSummary);
        }

        std::string combined;
        for (size_t i = 0; i < parts.size(); ++i)
        {
            if (i > 0)
                combined += " | ";
            combined += parts[i];
        }
        return combined;
    }


    SDK::AMarble* FindMarble(const std::string& targetUsername)
    {
        SDK::AMarbleRaceGameMode* ActiveGameMode = GetMarbleGameMode();
        if (!ActiveGameMode)
        {
            return nullptr; // Race hasn't started or GameMode couldn't be found
        }

        // Convert UTF-8 string into a wide string
        std::wstring wUsername = Utf8ToWide(targetUsername);
        if (wUsername.empty())
            return nullptr;

        // Unreal FString 
        SDK::FString ueUsername(wUsername.c_str());

        return ActiveGameMode->FindMarble(ueUsername);
    }
}
