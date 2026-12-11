#include "Race.h"
#include "../main.h"
#include <cmath>
#include <cwchar>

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
                return GameMode->FinishLine;
            }

            if (MemoryHelpers::IsValidLiveUObject(GameState) &&
                MemoryHelpers::IsValidLiveUObject(GameState->FinishLine) &&
                (!finishClass || GameState->FinishLine->IsA(finishClass)))
            {
                return GameState->FinishLine;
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
        g_ResultsScrollIndex = 0;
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

    void TurnCamera(float freeCamDistance)
    {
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

        if (cameraManager &&
            MemoryHelpers::IsValidLiveUObject(cameraManager->PCOwner))
        {
            playerController = cameraManager->PCOwner;
            SDK::FRotator currentRot = playerController->K2_GetActorRotation();

            currentRot.Pitch = -89.0f;
            currentRot.Yaw = -113.0f;

            cameraManager->FreeCamDistance = freeCamDistance;
            playerController->K2_SetActorRotation(currentRot, false);
            cameraManager->K2_SetActorRotation(currentRot, false);
            playerController->SetControlRotation(currentRot);
        }
        else
        {
            Logger::Printf("[!] Camera Manager or Player Controller not found.\n");
        }
    }

    SDK::AActor* GetCurrentCameraViewTarget()
    {
        SDK::APlayerController* playerController = GetLocalPlayerController();
        if (!MemoryHelpers::IsValidLiveUObject(playerController))
            return nullptr;

        SDK::AActor* viewTarget = playerController->GetViewTarget();
        return MemoryHelpers::IsValidLiveUObject(viewTarget) ? viewTarget : nullptr;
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
