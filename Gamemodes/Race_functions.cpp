#include "Race.h"
#include "../main.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cwchar>
#include <random>

namespace Mode_Race
{
    namespace
    {
        template <typename T>
        struct CachedUObject
        {
            T* Ptr = nullptr;
            int32_t Index = -1;

            void Reset()
            {
                Ptr = nullptr;
                Index = -1;
            }

            void Store(T* obj)
            {
                if (obj)
                {
                    Ptr = obj;
                    Index = obj->Index;
                }
                else
                {
                    Reset();
                }
            }

            T* GetIfValid()
            {
                if (!Ptr || Index < 0 || !SDK::UObject::GObjects)
                {
                    Reset();
                    return nullptr;
                }

                if (Index >= SDK::UObject::GObjects->Num())
                {
                    Reset();
                    return nullptr;
                }

                SDK::UObject* liveObj = SDK::UObject::GObjects->GetByIndex(Index);
                if (liveObj != static_cast<SDK::UObject*>(Ptr))
                {
                    Reset();
                    return nullptr;
                }

                SDK::UClass* targetClass = T::StaticClass();
                if (!targetClass ||
                    !MemoryHelpers::IsValidLiveUObject(liveObj) ||
                    !liveObj->IsA(targetClass))
                {
                    Reset();
                    return nullptr;
                }

                return Ptr;
            }
        };

        CachedUObject<SDK::AMarbleRaceHUDY2> g_CachedHUD;
        CachedUObject<SDK::UTopRacePositionsWidgetY2> g_CachedTopPositionsHUD;
        CachedUObject<SDK::URaceResultsWidgetY2> g_CachedResultsWidget;
        CachedUObject<SDK::AFinishLine> g_CachedFinishLine;
        int g_ResultsScrollIndex = 0;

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

            if (bHasFinishPos)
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
    }

    void ResetCachedRacePointers()
    {
        g_CachedHUD.Reset();
        g_CachedTopPositionsHUD.Reset();
        g_CachedResultsWidget.Reset();
        g_CachedFinishLine.Reset();
        g_ResultsScrollIndex = 0;
        ResetCinematicCameraState();
    }

    bool StartRaceMatch()
    {
        if (!SDK::UObject::GObjects)
            return false;

        SDK::UClass* raceMenuClass = SDK::UW_RaceUserFacingExperience_C::StaticClass();
        if (!raceMenuClass)
            return false;

        SDK::UW_RaceUserFacingExperience_C* RaceMenu = nullptr;

        const int initialCount = SDK::UObject::GObjects->Num();
        for (int i = initialCount - 1; i >= 0; --i)
        {
            if (i >= SDK::UObject::GObjects->Num())
                break;

            SDK::UObject* Obj = SDK::UObject::GObjects->GetByIndex(i);
            if (!MemoryHelpers::IsValidLiveUObject(Obj))
                continue;

            if (Obj->IsA(raceMenuClass))
            {
                if (Obj->GetFullName().find("Transient") != std::string::npos)
                {
                    RaceMenu = static_cast<SDK::UW_RaceUserFacingExperience_C*>(Obj);
                    break;
                }
            }
        }

        if (!RaceMenu || !MemoryHelpers::IsValidLiveUObject(RaceMenu->StartButton))
        {
            Logger::Printf("[Action Function]: Could not find RaceMenu or StartButton.\n");
            return false;
        }

        SDK::UFunction* BlueprintClickEvent = SDK::UObject::FindObject<SDK::UFunction>(
            "Function W_RaceUserFacingExperience.W_RaceUserFacingExperience_C.BndEvt__W_RaceUserFacingExperience_StartButton_K2Node_ComponentBoundEvent_6_CommonButtonBaseClicked__DelegateSignature");

        if (!BlueprintClickEvent)
        {
            Logger::Printf("[Action Function]: Could not find StartButton BlueprintClickEvent.\n");
            return false;
        }

        struct FClickParams { void* Button; };
        FClickParams Params{ RaceMenu->StartButton };

        Logger::Printf("[Action Function]: Triggering StartRaceMatch on GameThread...\n");
        GameThreadHook::CallOriginalProcessEvent(RaceMenu, BlueprintClickEvent, &Params);
        return true;
    }

    bool PressInGameButton(const std::string& buttonName)
    {
        if (!SDK::UObject::GObjects)
            return false;

        SDK::UClass* smallBtnClass = SDK::UW_MOSButton_Small_C::StaticClass();
        if (!smallBtnClass)
            return false;

        bool bClickedAtLeastOne = false;
        const int initialObjectCount = SDK::UObject::GObjects->Num();

        for (int i = initialObjectCount - 1; i >= 0; --i)
        {
            if (i >= SDK::UObject::GObjects->Num())
                break;

            SDK::UObject* Obj = SDK::UObject::GObjects->GetByIndex(i);
            if (!MemoryHelpers::IsValidLiveUObject(Obj))
                continue;

            if (!Obj->IsA(smallBtnClass))
                continue;

            // Skip garbage collected items
            std::string objName = Obj->GetName();
            if (objName.find("TRASH") != std::string::npos ||
                objName.find("Default__") != std::string::npos ||
                objName.find("REINST") != std::string::npos)
            {
                continue;
            }

            std::string fullName = Obj->GetFullName();

            // Loose matching: As long as it's the right button inside the Race Form
            if (fullName.find(buttonName) != std::string::npos &&
                fullName.find("RaceFormWidget") != std::string::npos)
            {
                SDK::UW_MOSButton_Small_C* JoinBtn = static_cast<SDK::UW_MOSButton_Small_C*>(Obj);

                Logger::Printf("[Action Function]: Forcing click on: %s\n", fullName.c_str());

                // Click it!
                JoinBtn->HandleButtonPressed();
                JoinBtn->HandleButtonClicked();
                JoinBtn->HandleButtonReleased();

                bClickedAtLeastOne = true;
            }
        }

        return bClickedAtLeastOne;
    }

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

    namespace
    {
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
        if (!MemoryHelpers::IsValidLiveUObject(resultsWidget) ||
            !MemoryHelpers::IsValidLiveUObject(resultsWidget->RaceResultsListView))
        {
            return false;
        }
        return resultsWidget->RaceResultsListView->ListItems.Num() > 0;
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

    bool ForceProceedToResults()
    {
        SDK::URaceWinnerWidgetY2* winnerWidget = FindVisibleRaceWinnerWidget();
        if (winnerWidget)
        {
            Logger::Printf("[Action Function]: Forcing game out of 'Awaiting' state and triggering Continue...\n");
            winnerWidget->SetIsAwaitingMatchResults(false);
            winnerWidget->OnContinueButtonClicked();
            return true;
        }
        return false;
    }

    std::vector<RaceResult> ExtractResultsFromListView(int maxPlayersToFetch)
    {
        if (maxPlayersToFetch <= 0)
            return {};

        std::vector<RaceResult> resultsArray(maxPlayersToFetch);
        SDK::URaceResultsWidgetY2* resultsWidget = GetActiveRaceResultsWidget();

        if (!resultsWidget || !resultsWidget->RaceResultsListView)
        {
            Logger::Printf("[Action Function]: Could not find active Race Results Widget.\n");
            return resultsArray;
        }

        auto* listView = resultsWidget->RaceResultsListView;
        const int totalPlayers = listView->ListItems.Num();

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

        for (int i = 0; i < totalPlayers; ++i)
        {
            SDK::UObject* rawItem = listView->ListItems[i];
            int32_t d = 0;
            float df = 0.0f;
            if (!rawItem ||
                !MemoryHelpers::SafeRead4Bytes(reinterpret_cast<uintptr_t>(rawItem), &d, &df) ||
                rawItem->IsDefaultObject() ||
                !rawItem->IsA(SDK::UPlayerRaceResultEntryDataObject::StaticClass()))
            {
                continue;
            }

            const uintptr_t baseAddr = reinterpret_cast<uintptr_t>(rawItem);
            int32_t rank = 0;
            float metricValue = 0.0f;
            int32_t statusFlag = 0;

            if (!MemoryHelpers::SafeCopyMemory(&rank, reinterpret_cast<void*>(baseAddr + 0xC8), sizeof(rank)) ||
                !MemoryHelpers::SafeCopyMemory(&metricValue, reinterpret_cast<void*>(baseAddr + 0xCC), sizeof(metricValue)) ||
                !MemoryHelpers::SafeCopyMemory(&statusFlag, reinterpret_cast<void*>(baseAddr + 0xF0), sizeof(statusFlag)))
            {
                continue;
            }

            const int placementIndex = rank - 1;
            if (placementIndex >= 0 && placementIndex < maxPlayersToFetch)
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

        if (validCount == 0)
        {
            return "[Action Function]: No results found. Is the race finished?";
        }

        return finalResults;
    }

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
        struct CinematicCameraState
        {
            bool bActive = false;
            bool bUsingNativeDirector = false;
            bool bDirectorRecoveryToChase = false;
            bool bAppliedCinePreset = false;
            std::chrono::steady_clock::time_point lastTickTime{};
            std::chrono::steady_clock::time_point lastReacquireAttempt{};
            std::chrono::steady_clock::time_point lastDebugLogTime{};
            std::chrono::steady_clock::time_point lastOcclusionCheckTime{};
            std::chrono::steady_clock::time_point occlusionHoldUntil{};
            std::chrono::steady_clock::time_point lastOcclusionLogTime{};
            std::chrono::steady_clock::time_point blendFinishTime{};
            std::chrono::steady_clock::time_point directorWatchdogLastCheck{};
            std::chrono::steady_clock::time_point directorBlockedSince{};
            std::chrono::steady_clock::time_point directorLastReplanTime{};
            std::chrono::steady_clock::time_point directorFinishShotSince{};
            std::chrono::steady_clock::time_point directorRecoveryResumeAt{};
            float elapsedSec = 0.0f;
            float currentYaw = -113.0f;
            float currentPitch = -26.0f;
            float currentDistance = 1550.0f;
            int lastLoggedShot = -1;
            int reacquireFailures = 0;

            bool bOcclusionOverrideActive = false;
            float occlusionTargetYaw = -113.0f;
            float occlusionTargetPitch = -32.0f;
            float occlusionDistanceScale = 1.0f;

            CachedUObject<SDK::AMarble> followedMarble;
            std::string followedMarbleName;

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
        };

        CinematicCameraState g_CineCam;

        constexpr double kCameraSocketOffsetZ = 85.0;
        constexpr double kCameraTargetOffsetZ = 30.0;
        constexpr float kBaseDirectorDistanceScale = 1.45f;
        constexpr float kDefaultChaseMinDistance = 1350.0f;
        constexpr float kDefaultChaseSpeedBonus = 750.0f;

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

        void RestoreDirectorSettings()
        {
            if (g_CineCam.bSavedDirectorSettings)
            {
                SDK::ARaceAutoCameraDirector* prevDirector = g_CineCam.lastDirector.GetIfValid();
                if (prevDirector)
                {
                    prevDirector->Settings = g_CineCam.origDirectorSettings;
                    prevDirector->SetActorEnableCollision(true);
                }
            }
            g_CineCam.lastDirector.Reset();
            g_CineCam.bSavedDirectorSettings = false;
            g_CineCam.appliedDirectorDistMult = -1.0f;
        }

        void ConfigureDirectorSettings(SDK::ARaceAutoCameraDirector* director, float customDistanceMult)
        {
            if (!MemoryHelpers::IsValidLiveUObject(director))
                return;

            const float clampedCustomMult = std::clamp(customDistanceMult, 0.45f, 2.5f);
            if (g_CineCam.bSavedDirectorSettings &&
                g_CineCam.lastDirector.GetIfValid() == director &&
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

            const auto& orig = g_CineCam.origDirectorSettings;
            auto& s = director->Settings;
            s = orig;

            // Keep the director actor itself collision-free so it never physically snags on track geometry.
            director->SetActorEnableCollision(false);

            // Push camera further back in general when unobstructed, with slightly higher vantage for drops.
            const float distMult = kBaseDirectorDistanceScale * clampedCustomMult;
            s.Framing.MinimumDistance = (std::max)(orig.Framing.MinimumDistance * distMult, 950.0f * clampedCustomMult);
            s.Framing.MaximumDistance = (std::max)(orig.Framing.MaximumDistance * (distMult * 1.08f), 3600.0f * clampedCustomMult);
            if (orig.Framing.FrameOccupancy > 0.0f)
            {
                s.Framing.FrameOccupancy = std::clamp(orig.Framing.FrameOccupancy * 0.78f, 0.22f, 0.85f);
            }

            if (orig.Geometry.EstablishingDistanceScale > 0.0f) s.Geometry.EstablishingDistanceScale = orig.Geometry.EstablishingDistanceScale * distMult;
            if (orig.Geometry.PackDistanceScale > 0.0f) s.Geometry.PackDistanceScale = orig.Geometry.PackDistanceScale * distMult;
            if (orig.Geometry.LeaderDistanceScale > 0.0f) s.Geometry.LeaderDistanceScale = orig.Geometry.LeaderDistanceScale * distMult;
            if (orig.Geometry.ChaseDistanceScale > 0.0f) s.Geometry.ChaseDistanceScale = orig.Geometry.ChaseDistanceScale * distMult;
            s.Geometry.CloseFollowDistance = (std::max)(orig.Geometry.CloseFollowDistance * distMult, 900.0f * clampedCustomMult);

            if (orig.Geometry.EstablishingHeightScale > 0.0f) s.Geometry.EstablishingHeightScale = orig.Geometry.EstablishingHeightScale * 1.20f;
            if (orig.Geometry.PackHeightScale > 0.0f) s.Geometry.PackHeightScale = orig.Geometry.PackHeightScale * 1.20f;
            if (orig.Geometry.LeaderHeightScale > 0.0f) s.Geometry.LeaderHeightScale = orig.Geometry.LeaderHeightScale * 1.25f;
            if (orig.Geometry.ChaseHeightScale > 0.0f) s.Geometry.ChaseHeightScale = orig.Geometry.ChaseHeightScale * 1.25f;
            if (orig.Geometry.CloseFollowHeight > 0.0f) s.Geometry.CloseFollowHeight = orig.Geometry.CloseFollowHeight * 1.20f;

            s.RaceCoverage.PreferredMinimumDistance = (std::max)(orig.RaceCoverage.PreferredMinimumDistance * distMult, 1100.0f * clampedCustomMult);
            if (orig.RaceCoverage.PreferredHeightScale > 0.0f) s.RaceCoverage.PreferredHeightScale = orig.RaceCoverage.PreferredHeightScale * 1.20f;
            if (orig.RaceCoverage.FrameOccupancy > 0.0f)
            {
                s.RaceCoverage.FrameOccupancy = std::clamp(orig.RaceCoverage.FrameOccupancy * 0.78f, 0.22f, 0.85f);
            }

            s.Laps.PreferredMinimumDistance = (std::max)(orig.Laps.PreferredMinimumDistance * distMult, 1100.0f * clampedCustomMult);
            if (orig.Laps.PreferredHeightScale > 0.0f) s.Laps.PreferredHeightScale = orig.Laps.PreferredHeightScale * 1.20f;

            if (orig.FinishCoverage.MinimumRadius > 0.0f) s.FinishCoverage.MinimumRadius = orig.FinishCoverage.MinimumRadius * distMult;
            if (orig.FinishCoverage.MaximumRadius > 0.0f) s.FinishCoverage.MaximumRadius = orig.FinishCoverage.MaximumRadius * distMult;
            s.FinishCoverage.IdleHoldSeconds = (orig.FinishCoverage.IdleHoldSeconds > 0.0f)
                ? (std::min)(orig.FinishCoverage.IdleHoldSeconds, 1.5f)
                : 1.5f;
            s.Story.FinishHoldSeconds = (orig.Story.FinishHoldSeconds > 0.0f)
                ? (std::min)(orig.Story.FinishHoldSeconds, 1.5f)
                : 1.5f;

            // Keep line-of-sight visibility enabled so the director avoids blocked views on sudden drops,
            // while removing path-blocking penalties so transitions never get stuck on geometry.
            s.Collision.CameraProbeRadius = (orig.Collision.CameraProbeRadius > 0.0f)
                ? std::clamp(orig.Collision.CameraProbeRadius, 4.0f, 12.0f)
                : 10.0f;
            s.Collision.CollisionClearance = (orig.Collision.CollisionClearance > 0.0f)
                ? std::clamp(orig.Collision.CollisionClearance, 8.0f, 24.0f)
                : 18.0f;
            s.Collision.MinimumCameraPathClearFraction = 0.0f;
            s.Collision.MinimumVisibleSubjectFraction = (std::max)(orig.Collision.MinimumVisibleSubjectFraction, 0.65f);
            s.Collision.MaximumOcclusionFraction = (orig.Collision.MaximumOcclusionFraction > 0.0f)
                ? (std::min)(orig.Collision.MaximumOcclusionFraction, 0.25f)
                : 0.25f;
            s.Collision.VisibilityLookAheadSeconds = (std::max)(orig.Collision.VisibilityLookAheadSeconds, 0.60f);
            s.Collision.PredictedObstructionGraceSeconds = (orig.Collision.PredictedObstructionGraceSeconds > 0.0f)
                ? (std::min)(orig.Collision.PredictedObstructionGraceSeconds, 0.20f)
                : 0.20f;

            s.ShotSelection.CurrentShotFailureGraceSeconds = (orig.ShotSelection.CurrentShotFailureGraceSeconds > 0.0f)
                ? (std::min)(orig.ShotSelection.CurrentShotFailureGraceSeconds, 0.20f)
                : 0.20f;
            s.Scoring.BlockedTransitionPenalty = 0.0f;

            // Speed up tracking/catch-up so the director keeps pace on sudden height drops.
            if (orig.Motion.PositionInterpolationSpeed > 0.0f) s.Motion.PositionInterpolationSpeed = orig.Motion.PositionInterpolationSpeed * 1.35f;
            s.Motion.CatchUpPositionInterpolationSpeed = (std::max)(orig.Motion.CatchUpPositionInterpolationSpeed * 1.65f, 10.0f);
            if (orig.Motion.MaximumMovementSpeed > 0.0f) s.Motion.MaximumMovementSpeed = orig.Motion.MaximumMovementSpeed * 1.50f;
            if (orig.Motion.MaximumCatchUpMovementSpeed > 0.0f) s.Motion.MaximumCatchUpMovementSpeed = orig.Motion.MaximumCatchUpMovementSpeed * 1.75f;
            if (orig.Motion.CollisionRetractionSpeed > 0.0f) s.Motion.CollisionRetractionSpeed = orig.Motion.CollisionRetractionSpeed * 1.50f;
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

        bool TryStartNativeDirector(SDK::APlayerController* pc, float customDistanceMult, std::string* outShotName)
        {
            if (outShotName)
                outShotName->clear();

            SDK::AMOSPlayerController* mosPC = AsMOSPlayerController(pc);
            if (!mosPC)
                return false;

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
            g_CineCam.bOcclusionOverrideActive = false;
            g_CineCam.directorWatchdogLastCheck = now;
            g_CineCam.directorBlockedSince = {};
            g_CineCam.directorLastReplanTime = {};
            g_CineCam.directorFinishShotSince = {};
            g_CineCam.lastLoggedShot = -1;

            std::string shotName = "Broadcast";
            if (MemoryHelpers::IsValidLiveUObject(mosPC->ProceduralRaceCameraDirector))
            {
                ConfigureDirectorSettings(mosPC->ProceduralRaceCameraDirector, customDistanceMult);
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

        float LerpAngleDeg(float currentDeg, float targetDeg, float alpha)
        {
            const double delta = NormalizeAngleDeg(static_cast<double>(targetDeg) - static_cast<double>(currentDeg));
            return static_cast<float>(NormalizeAngleDeg(static_cast<double>(currentDeg) + delta * static_cast<double>(alpha)));
        }

        void RestoreBoomOnLastMarble()
        {
            if (g_CineCam.bSavedBoom)
            {
                SDK::AMarble* prevMarble = g_CineCam.lastBoomMarble.GetIfValid();
                if (prevMarble && MemoryHelpers::IsValidLiveUObject(prevMarble->_CameraBoom))
                {
                    SDK::USpringArmComponent* boom = prevMarble->_CameraBoom;
                    boom->bDoCollisionTest = g_CineCam.bOrigDoCollisionTest ? 1 : 0;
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
            }
            g_CineCam.lastBoomMarble.Reset();
            g_CineCam.bSavedBoom = false;
        }

        void ApplyCinematicBoom(SDK::AMarble* marble)
        {
            if (!MemoryHelpers::IsValidLiveUObject(marble) ||
                !MemoryHelpers::IsValidLiveUObject(marble->_CameraBoom))
            {
                return;
            }

            SDK::USpringArmComponent* boom = marble->_CameraBoom;
            if (!g_CineCam.bSavedBoom || g_CineCam.lastBoomMarble.GetIfValid() != marble)
            {
                RestoreBoomOnLastMarble();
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

            boom->bDoCollisionTest = 0;
            boom->bUsePawnControlRotation = 0;
            boom->bInheritPitch = 0;
            boom->bInheritYaw = 0;
            boom->bInheritRoll = 0;
            boom->bAbsoluteRotation = 1;
            boom->bEnableCameraLag = 1;
            boom->CameraLagSpeed = 6.5f;
            boom->bEnableCameraRotationLag = 1;
            boom->CameraRotationLagSpeed = 5.0f;
            boom->bUseCameraLagSubstepping = 1;
            boom->SocketOffset = SDK::FVector{ 0.0, 0.0, kCameraSocketOffsetZ };
            boom->TargetOffset = SDK::FVector{ 0.0, 0.0, kCameraTargetOffsetZ };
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

            auto tryAdd = [&](SDK::AMarble* candidate)
            {
                if (!candidate || candidate == excludeMarble)
                    return;
                if (IsMarbleDeadOrInvalid(candidate))
                    return;
                if (IsMarbleFinished(candidate, gameMode, gameState, finishLine))
                    return;
                if (std::find(candidates.begin(), candidates.end(), candidate) != candidates.end())
                    return;
                candidates.push_back(candidate);
            };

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

            if (MemoryHelpers::IsValidLiveUObject(gameMode))
            {
                const int joined = (gameMode->PlayersJoined > 0) ? gameMode->PlayersJoined : 0;
                const int maxPos = std::clamp((std::max)(joined, 48), 16, 256);
                int consecutiveMisses = 0;
                for (int pos = 1; pos <= maxPos; ++pos)
                {
                    SDK::AMarble* byPos = gameMode->FindMarbleAtPosition(pos);
                    if (MemoryHelpers::IsValidLiveUObject(byPos) && byPos->IsA(marbleClass))
                    {
                        consecutiveMisses = 0;
                        tryAdd(byPos);
                    }
                    else
                    {
                        consecutiveMisses++;
                        if (pos > joined && consecutiveMisses >= 16)
                            break;
                    }
                }
            }

            return candidates;
        }

        SDK::AMarble* PickRandomAliveMarble(
            SDK::AMarbleRaceGameMode* gameMode,
            SDK::AMarbleRaceGameState* gameState,
            SDK::AFinishLine* finishLine,
            SDK::AMarble* excludeMarble)
        {
            std::vector<SDK::AMarble*> candidates = CollectAliveUnfinishedMarbles(gameMode, gameState, finishLine, excludeMarble);
            if (candidates.empty())
                return nullptr;

            static std::mt19937 rng{ std::random_device{}() };
            std::uniform_int_distribution<size_t> dist(0, candidates.size() - 1);
            return candidates[dist(rng)];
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
            if (!std::isfinite(dist) || dist < 55.0)
                return true;

            const double invDist = 1.0 / dist;
            const SDK::FVector traceStart{
                targetPoint.X + dx * invDist * 36.0,
                targetPoint.Y + dy * invDist * 36.0,
                targetPoint.Z + dz * invDist * 36.0
            };

            const SDK::TArray<SDK::AActor*> emptyIgnore{};
            const SDK::FLinearColor zeroColor{ 0.0f, 0.0f, 0.0f, 0.0f };
            SDK::FHitResult hit{};
            const bool bHit = SDK::UKismetSystemLibrary::SphereTraceSingle(
                marble,
                traceStart,
                camPos,
                14.0f,
                SDK::ETraceTypeQuery::TraceTypeQuery2,
                false,
                emptyIgnore,
                SDK::EDrawDebugTrace::None,
                &hit,
                true,
                zeroColor,
                zeroColor,
                0.0f);

            if (!bHit || !hit.bBlockingHit)
                return true;

            // Ignore hits on other marbles so pack racing does not falsely trigger occlusion recovery.
            if (SDK::UPrimitiveComponent* hitComp = hit.Component.Get())
            {
                if (MemoryHelpers::IsValidLiveUObject(hitComp))
                {
                    SDK::AActor* hitOwner = hitComp->GetOwner();
                    SDK::UClass* marbleClass = SDK::AMarble::StaticClass();
                    if (MemoryHelpers::IsValidLiveUObject(hitOwner) && marbleClass && hitOwner->IsA(marbleClass))
                    {
                        return true;
                    }
                }
            }

            if (outClearFraction)
            {
                *outClearFraction = std::clamp(hit.Time, 0.0f, 1.0f);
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
                0.0f, 35.0f, -35.0f, 70.0f, -70.0f, 110.0f, -110.0f, 145.0f, -145.0f, 180.0f
            };
            static constexpr float kCandidatePitches[] = {
                -26.0f, -42.0f, -58.0f, -15.0f, -74.0f
            };
            static constexpr float kDistanceScales[] = {
                1.0f, 0.68f, 0.45f
            };

            bool bFoundClear = false;
            double bestClearScore = 1e30;
            float bestClearYaw = currentYaw;
            float bestClearPitch = currentPitch;
            float bestClearScale = 1.0f;

            float bestFallbackFrac = -1.0f;
            double bestFallbackScore = 1e30;
            float bestFallbackYaw = currentYaw;
            float bestFallbackPitch = -48.0f;
            float bestFallbackScale = 0.45f;

            for (float distScale : kDistanceScales)
            {
                const float armLen = (std::max)(220.0f, desiredDistance * distScale);
                for (float candPitch : kCandidatePitches)
                {
                    for (float yawOff : kYawOffsets)
                    {
                        const float candYaw = static_cast<float>(NormalizeAngleDeg(static_cast<double>(preferredYaw) + static_cast<double>(yawOff)));
                        const SDK::FVector candPos = ComputeSpringArmCameraPos(pivot, candPitch, candYaw, armLen, socketOffsetZ);
                        float clearFrac = 1.0f;
                        const bool bClear = ProbeCameraSightline(marble, marbleLoc, candPos, &clearFrac);

                        const double yawDeltaCurrent = std::abs(NormalizeAngleDeg(static_cast<double>(candYaw) - static_cast<double>(currentYaw)));
                        const double pitchDeltaCurrent = std::abs(static_cast<double>(candPitch) - static_cast<double>(currentPitch));
                        const double yawDeltaPref = std::abs(NormalizeAngleDeg(static_cast<double>(candYaw) - static_cast<double>(preferredYaw)));
                        const double pitchDeltaPref = std::abs(static_cast<double>(candPitch) - static_cast<double>(preferredPitch));

                        const double score =
                            yawDeltaCurrent * 0.70 +
                            pitchDeltaCurrent * 1.10 +
                            yawDeltaPref * 0.35 +
                            pitchDeltaPref * 0.50;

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

        void SeedChaseFromMarbleOrController(SDK::APlayerController* pc, SDK::AMarble* marble)
        {
            SDK::FRotator seedRot = pc->GetControlRotation();
            if (marble && MemoryHelpers::IsValidLiveUObject(marble->_CameraBoom))
            {
                seedRot = marble->_CameraBoom->K2_GetComponentRotation();
                const float armLen = marble->_CameraBoom->TargetArmLength;
                if (std::isfinite(armLen) && armLen >= 150.0f && armLen <= 6000.0f)
                {
                    g_CineCam.currentDistance = armLen;
                }
                ApplyCinematicBoom(marble);
            }
            g_CineCam.currentYaw = static_cast<float>(NormalizeAngleDeg(seedRot.Yaw));
            g_CineCam.currentPitch = static_cast<float>(std::clamp(NormalizeAngleDeg(seedRot.Pitch), -85.0, -10.0));
            g_CineCam.trackedVelocityMarble.Reset();
            g_CineCam.bHasPrevMarbleLoc = false;
        }

        bool SwitchToMarbleSmooth(
            SDK::APlayerController* pc,
            SDK::AMarble* targetMarble,
            float blendTime,
            const char* reason)
        {
            if (!MemoryHelpers::IsValidLiveUObject(pc) || !MemoryHelpers::IsValidLiveUObject(targetMarble))
                return false;

            const float clampedBlend = std::clamp(blendTime, 0.0f, 3.0f);
            SDK::UMOSGameplayStatics::SetViewTarget_Marble(
                pc,
                targetMarble,
                clampedBlend,
                SDK::EViewTargetBlendFunction::VTBlend_Cubic,
                2.0f,
                false);

            if (pc->GetViewTarget() != targetMarble)
            {
                if (SDK::AMarbleRacePlayerController* racePC = AsMarbleRacePlayerController(pc))
                {
                    racePC->SetViewTarget_Marble(targetMarble);
                }
            }

            const auto now = std::chrono::steady_clock::now();
            g_CineCam.followedMarble.Store(targetMarble);
            g_CineCam.followedMarbleName = ExtractMarbleNameUtf8(targetMarble);
            g_CineCam.bOcclusionOverrideActive = false;
            g_CineCam.occlusionDistanceScale = 1.0f;
            g_CineCam.lastOcclusionCheckTime = {};
            g_CineCam.occlusionHoldUntil = {};
            g_CineCam.blendFinishTime = now + std::chrono::milliseconds(static_cast<int>(clampedBlend * 1000.0f) + 120);
            g_CineCam.reacquireFailures = 0;

            if (g_CineCam.bActive)
            {
                SeedChaseFromMarbleOrController(pc, targetMarble);
            }

            Logger::Printf("[Camera] Switched to %s (%s).\n",
                g_CineCam.followedMarbleName.empty() ? targetMarble->GetName().c_str() : g_CineCam.followedMarbleName.c_str(),
                reason ? reason : "switch");
            return true;
        }
    }

    void ResetCinematicCameraState()
    {
        StopNativeDirector(GetLocalPlayerController());
        RestoreBoomOnLastMarble();
        if (g_CineCam.bAppliedCinePreset)
        {
            ApplyCineLookPresetSafe(SDK::ECineCameraLookPreset::Off, false);
        }
        g_CineCam = CinematicCameraState{};
    }

    bool FocusMarbleAtPositionSmooth(int position, float blendTime)
    {
        if (position < 1)
            position = 1;

        SDK::APlayerController* playerController = GetLocalPlayerController();
        SDK::AMarbleRaceGameMode* gameMode = GetMarbleGameMode();
        if (!MemoryHelpers::IsValidLiveUObject(playerController) || !MemoryHelpers::IsValidLiveUObject(gameMode))
        {
            return false;
        }

        SDK::AMarble* targetMarble = gameMode->FindMarbleAtPosition(position);
        if (!MemoryHelpers::IsValidLiveUObject(targetMarble))
        {
            return false;
        }

        // Explicit marble focus hands control to our chase camera until race end (switching to a random alive player on finish/death).
        if (g_CineCam.bUsingNativeDirector)
        {
            StopNativeDirector(playerController);
            g_CineCam.bUsingNativeDirector = false;
        }
        g_CineCam.bDirectorRecoveryToChase = false;
        return SwitchToMarbleSmooth(playerController, targetMarble, blendTime, "position focus");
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
            RestoreBoomOnLastMarble();
            if (g_CineCam.bAppliedCinePreset)
            {
                ApplyCineLookPresetSafe(SDK::ECineCameraLookPreset::Off, false);
            }
            g_CineCam.bActive = false;
            g_CineCam.bUsingNativeDirector = false;
            g_CineCam.bDirectorRecoveryToChase = false;
            g_CineCam.bAppliedCinePreset = false;
            g_CineCam.bOcclusionOverrideActive = false;
            g_CineCam.lastLoggedShot = -1;
            g_CineCam.followedMarble.Reset();
            g_CineCam.followedMarbleName.clear();
            Logger::Printf("[Camera] Disabled.\n");
            return true;
        }

        if (!MemoryHelpers::IsValidLiveUObject(playerController))
        {
            Logger::Printf("[Camera] Failed to enable: PlayerController not found.\n");
            return false;
        }

        const auto now = std::chrono::steady_clock::now();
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
            if (!IsMarbleDeadOrInvalid(candidate) && !IsMarbleFinished(candidate, gameMode, gameState, finishLine))
            {
                activeMarble = candidate;
            }
        }

        if (!activeMarble && MemoryHelpers::IsValidLiveUObject(gameMode))
        {
            SDK::AMarble* leader = gameMode->FindMarbleAtPosition(1);
            if (MemoryHelpers::IsValidLiveUObject(leader) &&
                !IsMarbleDeadOrInvalid(leader) &&
                !IsMarbleFinished(leader, gameMode, gameState, finishLine))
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
            SDK::AMarble* fallbackLeader = gameMode->FindMarbleAtPosition(1);
            if (MemoryHelpers::IsValidLiveUObject(fallbackLeader))
            {
                activeMarble = fallbackLeader;
                bNeedsViewTargetSwitch = true;
            }
        }

        g_CineCam.bActive = true;
        g_CineCam.bUsingNativeDirector = false;
        g_CineCam.bDirectorRecoveryToChase = false;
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
                    ConfigureDirectorSettings(director, customDistMult);

                    const auto shot = director->GetActiveShot();
                    const int shotInt = static_cast<int>(shot);
                    if (shotInt != g_CineCam.lastLoggedShot)
                    {
                        g_CineCam.lastLoggedShot = shotInt;
                        Logger::Printf("[Camera] Director shot -> %s\n", AutoCameraShotTypeToString(shot));
                    }

                    // Periodic watchdog: detect blocked views (e.g. sudden drops) or lingering on finished racers.
                    if (g_CineCam.directorWatchdogLastCheck == std::chrono::steady_clock::time_point{} ||
                        (now - g_CineCam.directorWatchdogLastCheck) >= std::chrono::milliseconds(120))
                    {
                        g_CineCam.directorWatchdogLastCheck = now;

                        std::vector<SDK::AMarble*> aliveMarbles = CollectAliveUnfinishedMarbles(gameMode, gameState, finishLine, nullptr);

                        // A. Don't linger on Finish/FinishOverview while alive racers are still racing.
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

                            if (finishElapsedMs >= 4200)
                            {
                                Logger::Printf("[Camera] Director stayed on %s with %zu alive player(s); switching to a random alive player.\n",
                                    AutoCameraShotTypeToString(shot), aliveMarbles.size());
                                StopNativeDirector(playerController);
                                g_CineCam.bUsingNativeDirector = false;
                                g_CineCam.bDirectorRecoveryToChase = true;
                                g_CineCam.directorRecoveryResumeAt = now + std::chrono::seconds(5);
                                if (SDK::AMarble* nextAlive = PickRandomAliveMarble(gameMode, gameState, finishLine, nullptr))
                                {
                                    SwitchToMarbleSmooth(playerController, nextAlive, 0.75f, "player finished");
                                }
                                return;
                            }
                            else if (finishElapsedMs >= 2200 &&
                                (g_CineCam.directorLastReplanTime == std::chrono::steady_clock::time_point{} ||
                                 (now - g_CineCam.directorLastReplanTime) >= std::chrono::milliseconds(1200)))
                            {
                                g_CineCam.directorLastReplanTime = now;
                                director->ForceReplan();
                                Logger::Printf("[Camera] Director lingering on %s with alive players racing; forcing replan.\n",
                                    AutoCameraShotTypeToString(shot));
                            }
                        }
                        else
                        {
                            g_CineCam.directorFinishShotSince = {};
                        }

                        // B. Sightline check from live director camera to the nearest alive marbles.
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
                            // Select up to 3 alive marbles closest to the director camera.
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
                                if (g_CineCam.directorBlockedSince == std::chrono::steady_clock::time_point{})
                                {
                                    g_CineCam.directorBlockedSince = now;
                                }
                                const auto blockedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                                    now - g_CineCam.directorBlockedSince).count();

                                if (blockedMs >= 1400)
                                {
                                    Logger::Printf("[Camera] Director view stayed blocked for %lldms (shot=%s); switching to unblocked chase camera temporarily.\n",
                                        static_cast<long long>(blockedMs),
                                        AutoCameraShotTypeToString(shot));
                                    StopNativeDirector(playerController);
                                    g_CineCam.bUsingNativeDirector = false;
                                    g_CineCam.bDirectorRecoveryToChase = true;
                                    g_CineCam.directorRecoveryResumeAt = now + std::chrono::seconds(6);
                                    SDK::AMarble* target = closestMarbles[0] ? closestMarbles[0] : PickRandomAliveMarble(gameMode, gameState, finishLine, nullptr);
                                    if (target)
                                    {
                                        SwitchToMarbleSmooth(playerController, target, 0.55f, "director occlusion recovery");
                                    }
                                    return;
                                }
                                else if (blockedMs >= 350 &&
                                    (g_CineCam.directorLastReplanTime == std::chrono::steady_clock::time_point{} ||
                                     (now - g_CineCam.directorLastReplanTime) >= std::chrono::milliseconds(900)))
                                {
                                    g_CineCam.directorLastReplanTime = now;
                                    director->ForceReplan();
                                    Logger::Printf("[Camera] Director view blocked (shot=%s); forcing replan.\n",
                                        AutoCameraShotTypeToString(shot));
                                }
                            }
                            else
                            {
                                g_CineCam.directorBlockedSince = {};
                            }
                        }
                    }
                }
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
                RestoreBoomOnLastMarble();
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
                followCam->SetActorEnableCollision(false);
                if (MemoryHelpers::IsValidLiveUObject(followCam->CameraBoom))
                {
                    followCam->CameraBoom->bDoCollisionTest = 0;
                    SDK::FRotator boomRot = followCam->CameraBoom->K2_GetComponentRotation();
                    boomRot.Pitch = -24.0;
                    boomRot.Roll = 0.0;
                    SDK::FHitResult hit{};
                    followCam->CameraBoom->K2_SetWorldRotation(boomRot, false, &hit, true);
                }
            }

            const bool bRetryReady = bHadFollowedPlayer ||
                g_CineCam.lastReacquireAttempt == std::chrono::steady_clock::time_point{} ||
                (now - g_CineCam.lastReacquireAttempt) >= std::chrono::milliseconds(300);

            if (bRetryReady)
            {
                g_CineCam.lastReacquireAttempt = now;
                if (SDK::AMarble* randomAlive = PickRandomAliveMarble(gameMode, gameState, finishLine, nullptr))
                {
                    SwitchToMarbleSmooth(
                        playerController,
                        randomAlive,
                        0.65f,
                        bHadFollowedPlayer ? "player died" : "acquire alive player");
                    return;
                }

                // Clear tracked name once we've tried switching so we throttle retries cleanly if 0 alive players remain.
                if (bHadFollowedPlayer)
                {
                    g_CineCam.followedMarble.Reset();
                    g_CineCam.followedMarbleName.clear();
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
            return;
        }

        auto* marble = static_cast<SDK::AMarble*>(viewTarget);

        // 2. If the previously followed player died and the engine auto-switched view targets, pick a fresh random alive player.
        if (!g_CineCam.followedMarbleName.empty() && prevFollowed != marble)
        {
            const bool bPrevDied = (prevFollowed == nullptr) || IsMarbleDeadOrInvalid(prevFollowed);
            if (bPrevDied)
            {
                if (SDK::AMarble* randomAlive = PickRandomAliveMarble(gameMode, gameState, finishLine, prevFollowed))
                {
                    SwitchToMarbleSmooth(playerController, randomAlive, 0.65f, "player died");
                    return;
                }
            }
        }

        // 3. If the currently followed player died / was eliminated, switch to a random alive player.
        if (IsMarbleDeadOrInvalid(marble))
        {
            if (SDK::AMarble* randomAlive = PickRandomAliveMarble(gameMode, gameState, finishLine, marble))
            {
                SwitchToMarbleSmooth(playerController, randomAlive, 0.65f, "player died");
                return;
            }
        }

        // 4. If the currently followed player has finished the race, switch to a random alive (unfinished) player.
        if (IsMarbleFinished(marble, gameMode, gameState, finishLine))
        {
            if (SDK::AMarble* randomAlive = PickRandomAliveMarble(gameMode, gameState, finishLine, marble))
            {
                SwitchToMarbleSmooth(playerController, randomAlive, 0.75f, "player finished");
                return;
            }
        }

        if (prevFollowed != marble)
        {
            g_CineCam.followedMarble.Store(marble);
            g_CineCam.followedMarbleName = ExtractMarbleNameUtf8(marble);
            g_CineCam.bOcclusionOverrideActive = false;
            g_CineCam.occlusionDistanceScale = 1.0f;
            g_CineCam.lastOcclusionCheckTime = {};
            SeedChaseFromMarbleOrController(playerController, marble);
        }

        ApplyCinematicBoom(marble);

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
                    g_CineCam.occlusionHoldUntil = now + std::chrono::milliseconds(1100);
                }
                else if (!bLiveCamBlocked && now >= g_CineCam.occlusionHoldUntil)
                {
                    const SDK::FVector chaseCamPos = ComputeSpringArmCameraPos(
                        pivot,
                        chasePitch,
                        chaseYaw,
                        baseTargetDistance,
                        kCameraSocketOffsetZ);
                    if (ProbeCameraSightline(marble, marbleLoc, chaseCamPos, nullptr))
                    {
                        g_CineCam.bOcclusionOverrideActive = false;
                        g_CineCam.occlusionDistanceScale = 1.0f;
                    }
                    else
                    {
                        // Normal chase angle is still obstructed; hold our clear override angle.
                        g_CineCam.occlusionHoldUntil = now + std::chrono::milliseconds(450);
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
                    g_CineCam.occlusionHoldUntil = now + std::chrono::milliseconds(1100);

                    if (g_CineCam.lastOcclusionLogTime == std::chrono::steady_clock::time_point{} ||
                        (now - g_CineCam.lastOcclusionLogTime) >= std::chrono::seconds(1))
                    {
                        g_CineCam.lastOcclusionLogTime = now;
                        Logger::Printf("[Camera] View blocked (marble=%s, velZ=%.0f); %s yaw=%.1f pitch=%.1f distScale=%.2f\n",
                            g_CineCam.followedMarbleName.empty() ? marble->GetName().c_str() : g_CineCam.followedMarbleName.c_str(),
                            vel.Z,
                            bFoundFullyClear ? "swinging to clear angle" : "pulling in to best sightline",
                            newYaw,
                            newPitch,
                            newScale);
                    }
                }
            }
        }

        // Speed up boom lag during sudden vertical drops or occlusion recovery so the camera does not hang above ledges.
        if (MemoryHelpers::IsValidLiveUObject(marble->_CameraBoom))
        {
            float lagSpeed = 6.5f;
            float rotLagSpeed = 5.0f;
            if (vel.Z < -300.0)
            {
                const float dropFactor = static_cast<float>(std::clamp((-vel.Z - 300.0) / 900.0, 0.0, 1.0));
                lagSpeed = 6.5f + dropFactor * 10.5f;
                rotLagSpeed = 5.0f + dropFactor * 5.0f;
            }
            if (g_CineCam.bOcclusionOverrideActive)
            {
                lagSpeed = (std::max)(lagSpeed, 15.0f);
                rotLagSpeed = (std::max)(rotLagSpeed, 12.0f);
            }
            marble->_CameraBoom->CameraLagSpeed = lagSpeed;
            marble->_CameraBoom->CameraRotationLagSpeed = rotLagSpeed;
        }

        const float targetYaw = g_CineCam.bOcclusionOverrideActive ? g_CineCam.occlusionTargetYaw : chaseYaw;
        const float targetPitch = g_CineCam.bOcclusionOverrideActive ? g_CineCam.occlusionTargetPitch : chasePitch;
        const float yawRate = g_CineCam.bOcclusionOverrideActive ? 10.5f : chaseYawRate;
        const float pitchRate = g_CineCam.bOcclusionOverrideActive ? 10.5f : chasePitchRate;

        const float yawAlpha = 1.0f - std::exp(-yawRate * dt);
        const float pitchAlpha = 1.0f - std::exp(-pitchRate * dt);
        g_CineCam.currentYaw = LerpAngleDeg(g_CineCam.currentYaw, targetYaw, yawAlpha);
        g_CineCam.currentPitch = std::clamp(
            g_CineCam.currentPitch + (targetPitch - g_CineCam.currentPitch) * pitchAlpha,
            -85.0f,
            -10.0f);

        SDK::FRotator newRot;
        newRot.Pitch = static_cast<double>(g_CineCam.currentPitch);
        newRot.Yaw = static_cast<double>(g_CineCam.currentYaw);
        newRot.Roll = 0.0;

        // Rotate AMarble's spring arm directly in world space (AMarble is not possessed by PC, so PC->SetControlRotation alone does not rotate _CameraBoom).
        if (MemoryHelpers::IsValidLiveUObject(marble->_CameraBoom))
        {
            SDK::FHitResult sweepHit{};
            marble->_CameraBoom->K2_SetWorldRotation(newRot, false, &sweepHit, true);
        }
        marble->_SpringArmRotation = newRot;
        playerController->SetControlRotation(newRot);

        const float effectiveScale = g_CineCam.bOcclusionOverrideActive ? g_CineCam.occlusionDistanceScale : 1.0f;
        const float targetDistance = (std::max)(200.0f, baseTargetDistance * effectiveScale);
        const float distRate = g_CineCam.bOcclusionOverrideActive ? 7.5f : 2.8f;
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

    bool ClickNextRandomTrack()
    {
        SDK::AMarbleRaceHUDY2* HUD = GetActiveMarbleHUD();
        if (HUD && MemoryHelpers::IsValidLiveUObject(HUD->MarbleRaceWidget))
        {
            SDK::UButton* RandomBtn = HUD->MarbleRaceWidget->RandomTrackButton;
            if (!MemoryHelpers::IsValidLiveUObject(RandomBtn) ||
                !RandomBtn->IsVisible() ||
                !RandomBtn->GetIsEnabled())
            {
                Logger::Printf("[Action Function]: RandomTrackButton is not visible or enabled for this race mode.\n");
                return false;
            }

            Logger::Printf("[Action Function]: Safely firing Random Track via the HUD! <<\n");
            HUD->MarbleRaceWidget->OnRandomTrackButtonClicked();
            return true;
        }

        Logger::Printf("[Action Function]: Could not find active HUD or MarbleRaceWidget.\n");
        return false;
    }

    bool ClickReturnToRaceMenu()
    {
        SDK::AMarbleRaceHUDY2* HUD = GetActiveMarbleHUD();
        if (HUD && MemoryHelpers::IsValidLiveUObject(HUD->MarbleRaceWidget))
        {
            SDK::UButton* MainMenuBtn = HUD->MarbleRaceWidget->MainMenuButton;
            if (!MemoryHelpers::IsValidLiveUObject(MainMenuBtn) ||
                !MainMenuBtn->IsVisible() ||
                !MainMenuBtn->GetIsEnabled())
            {
                Logger::Printf("[Action Function]: MainMenuButton is not visible or enabled.\n");
                return false;
            }

            Logger::Printf("[Action Function]: Safely firing Main Menu via the HUD! <<\n");
            HUD->MarbleRaceWidget->OnMainMenuButtonClicked();
            return true;
        }

        Logger::Printf("[Action Function]: Could not find active HUD or MarbleRaceWidget.\n");
        return false;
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

    bool AutoScrollRaceResults(int searchTick)
    {
        if (searchTick % 20 != 0)
            return false;

        SDK::URaceResultsWidgetY2* resultsWidget = GetActiveRaceResultsWidget();
        if (!resultsWidget || !resultsWidget->RaceResultsListView)
            return false;

        const int totalItems = resultsWidget->RaceResultsListView->ListItems.Num();
        if (totalItems > 0)
        {
            if (g_ResultsScrollIndex >= totalItems || g_ResultsScrollIndex < 0)
                g_ResultsScrollIndex = 0;

            // Bring the next item into view
            resultsWidget->RaceResultsListView->ScrollIndexIntoView(g_ResultsScrollIndex);

            g_ResultsScrollIndex++;

            // Loop back to the top when it reaches the bottom
            if (g_ResultsScrollIndex >= totalItems)
            {
                g_ResultsScrollIndex = 0;
            }
        }
        return true;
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

        if (GameMode->IsA(SDK::AMarbleLapsRaceGameMode::StaticClass()))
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
        std::vector<RaceResult> scoreboard = ExtractLiveScoreboard(position);
        for (const auto& entry : scoreboard)
        {
            if (entry.bIsValid && entry.Rank == position)
            {
                std::string clean = CleanPlayerNameUtf8(entry.PlayerName);
                if (!clean.empty() && clean != "Unknown")
                {
                    playerName = clean;
                    break;
                }
            }
        }
        if (playerName.empty() && static_cast<int>(scoreboard.size()) >= position)
        {
            std::string clean = CleanPlayerNameUtf8(scoreboard[position - 1].PlayerName);
            if (!clean.empty() && clean != "Unknown")
            {
                playerName = clean;
            }
        }

        SDK::AMarble* targetMarble = nullptr;
        if (GameMode)
        {
            if (!playerName.empty())
            {
                targetMarble = FindMarbleByNameSafe(GameMode, playerName);
            }
            if (!targetMarble)
            {
                SDK::AMarble* byPos = GameMode->FindMarbleAtPosition(position);
                if (MemoryHelpers::IsValidLiveUObject(byPos))
                {
                    targetMarble = byPos;
                    if (playerName.empty())
                    {
                        playerName = ExtractMarbleNameUtf8(byPos);
                    }
                }
            }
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

    std::string GetJoinedPlayers(int amount, bool* outSuccess)
    {
        if (outSuccess) *outSuccess = false;

        if (amount <= 0) 
            return "Invalid amount requested.";

        if (amount > 1000) amount = 1000;

        SDK::UClass* gameStateClass = SDK::AMOSGameState::StaticClass();
        if (!gameStateClass)
            return "Could not find active game state.";

        SDK::AMOSGameState* ActiveGameState = nullptr;
        int32_t d = 0; float df = 0.0f;

        // Fast-path via UWorld -> GameState
        SDK::UWorld* World = SDK::UWorld::GetWorld();
        if (World && MemoryHelpers::SafeRead4Bytes(reinterpret_cast<uintptr_t>(World), &d, &df))
        {
            SDK::AGameStateBase* GS = World->GameState;
            if (MemoryHelpers::IsValidLiveUObject(GS) && GS->IsA(gameStateClass))
            {
                ActiveGameState = static_cast<SDK::AMOSGameState*>(GS);
            }
        }

        // Fallback: scan GObjects backwards
        if (!ActiveGameState && SDK::UObject::GObjects)
        {
            const int initialCount = SDK::UObject::GObjects->Num();
            for (int i = initialCount - 1; i >= 0; --i)
            {
                if (i >= SDK::UObject::GObjects->Num())
                    break;

                SDK::UObject* Obj = SDK::UObject::GObjects->GetByIndex(i);
                if (!MemoryHelpers::IsValidLiveUObject(Obj))
                    continue;

                if (Obj->IsA(gameStateClass))
                {
                    ActiveGameState = static_cast<SDK::AMOSGameState*>(Obj);
                    break;
                }
            }
        }

        if (!ActiveGameState) 
            return "Could not find active game state.";

        if (outSuccess) *outSuccess = true;

        // Grab the native array of viewers!
        SDK::TArray<SDK::AMOSPlayerState*> ViewersArray = ActiveGameState->GetViewers();

        if (ViewersArray.Num() == 0) 
            return "No players have joined the lobby yet.";

        std::string result;
        const int limit = amount < ViewersArray.Num() ? amount : ViewersArray.Num();

        // Iterate through their array
        for (int i = 0; i < limit; ++i)
        {
            SDK::AMOSPlayerState* PlayerState = ViewersArray[i];
            if (!MemoryHelpers::IsValidLiveUObject(PlayerState))
                continue;

            // Extract and sanitize the name (UTF-8 safe)
            SDK::FString ueName = PlayerState->GetPlayerName();
            std::string cleanName = CleanPlayerNameUtf8(ueName.ToWString());

            if (!cleanName.empty())
            {
                if (!result.empty()) result += ", ";
                result += cleanName;
            }
        }

        return result.empty() ? "No valid player names found." : result;
    }

    float ApplyGravity(float newGravity, bool* outApplied)
    {
        float oldGravity = -3920.0f; // fallback
        bool bApplied = false;

        if (!SDK::UObject::GObjects)
        {
            if (outApplied) *outApplied = false;
            return oldGravity;
        }

        SDK::UClass* worldSettingsClass = SDK::AWorldSettings::StaticClass();
        if (!worldSettingsClass)
        {
            if (outApplied) *outApplied = false;
            return oldGravity;
        }

        const int numObjects = SDK::UObject::GObjects->Num();
        for (int i = 0; i < numObjects; ++i)
        {
            if (i >= SDK::UObject::GObjects->Num())
                break;

            SDK::UObject* Obj = SDK::UObject::GObjects->GetByIndex(i);
            if (!MemoryHelpers::IsValidLiveUObject(Obj))
                continue;

            // Target the WorldSettings class where GlobalGravityZ lives
            if (Obj->IsA(worldSettingsClass))
            {
                SDK::AWorldSettings* WorldSettings = static_cast<SDK::AWorldSettings*>(Obj);

                // Grab the original gravity before overwriting
                oldGravity = WorldSettings->GlobalGravityZ;

                // Apply new gravity
                WorldSettings->GlobalGravityZ = newGravity;
                WorldSettings->bGlobalGravitySet = true;
                bApplied = true;
            }
        }

        if (outApplied) *outApplied = bApplied;
        return oldGravity;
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
