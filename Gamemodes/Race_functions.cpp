#include "Race.h"
#include "../main.h"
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

        std::string ExtractMarbleNameUtf8(SDK::AMarble* Marble)
        {
            if (!Marble)
                return "";

            int32_t d = 0;
            float df = 0.0f;
            if (!MemoryHelpers::SafeRead4Bytes(reinterpret_cast<uintptr_t>(Marble), &d, &df))
                return "";

            if (Marble->PlayerState && MemoryHelpers::SafeRead4Bytes(reinterpret_cast<uintptr_t>(Marble->PlayerState), &d, &df))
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

            return "";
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

    void ForceProceedToResults()
    {
        if (!SDK::UObject::GObjects)
            return;

        SDK::UClass* winnerClass = SDK::URaceWinnerWidgetY2::StaticClass();
        if (!winnerClass)
            return;

        SDK::URaceWinnerWidgetY2* winnerWidget = nullptr;
        const int initialCount = SDK::UObject::GObjects->Num();
        for (int i = initialCount - 1; i >= 0; --i)
        {
            if (i >= SDK::UObject::GObjects->Num())
                break;

            SDK::UObject* Obj = SDK::UObject::GObjects->GetByIndex(i);
            if (!MemoryHelpers::IsValidLiveUObject(Obj))
                continue;

            if (Obj->IsA(winnerClass))
            {
                winnerWidget = static_cast<SDK::URaceWinnerWidgetY2*>(Obj);
                break;
            }
        }

        if (winnerWidget)
        {
            Logger::Printf("[Action Function]: Forcing game out of 'Awaiting' state and triggering Continue...\n");
            winnerWidget->SetIsAwaitingMatchResults(false);
            winnerWidget->OnContinueButtonClicked();
        }
        else
        {
            Logger::Printf("[Action Function]: RaceWinnerWidgetY2 not found in memory.\n");
        }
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

                finalResults.append(" | ");
            }
        }

        if (validCount == 0)
        {
            return "[Action Function]: No results found. Is the race finished?";
        }

        return finalResults;
    }

    void TurnCamera()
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

            cameraManager->FreeCamDistance = 4500.0f;
            playerController->K2_SetActorRotation(currentRot, false);
            cameraManager->K2_SetActorRotation(currentRot, false);
            playerController->SetControlRotation(currentRot);
        }
        else
        {
            Logger::Printf("[!] Camera Manager or Player Controller not found.\n");
        }
    }

    bool SetFocusCameraDistance(float distance)
    {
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
            SDK::UClass* marbleClass = SDK::AMarble::StaticClass();
            if (marbleClass &&
                MemoryHelpers::IsValidLiveUObject(viewTarget) &&
                viewTarget->IsA(marbleClass))
            {
                auto* marble = static_cast<SDK::AMarble*>(viewTarget);
                if (MemoryHelpers::IsValidLiveUObject(marble->_CameraBoom))
                {
                    marble->_CameraBoom->TargetArmLength = distance;
                    bUpdated = true;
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
        if (!TopPositionsHUD || !TopPositionsHUD->PositionsPanel)
        {
            return liveResults;
        }

        // Extract from the Vertical Box
        // UVerticalBox inherits from UPanelWidget, which contains the children array.
        const int childCount = TopPositionsHUD->PositionsPanel->GetChildrenCount();
        const int fetchCount = (maxPlayersToFetch < childCount) ? maxPlayersToFetch : childCount;

        for (int i = 0; i < fetchCount; ++i)
        {
            // Get the raw child widget from the UI slot
            SDK::UWidget* rawChild = TopPositionsHUD->PositionsPanel->GetChildAt(i);
            int32_t d = 0; float df = 0.0f;
            if (!rawChild ||
                !MemoryHelpers::SafeRead4Bytes(reinterpret_cast<uintptr_t>(rawChild), &d, &df) ||
                !rawChild->IsA(SDK::UTopRacePositionEntryWidgetY2::StaticClass()))
            {
                continue;
            }

            // Cast it to the Entry Widget
            SDK::UTopRacePositionEntryWidgetY2* Entry = static_cast<SDK::UTopRacePositionEntryWidgetY2*>(rawChild);

            RaceResult result;
            result.Rank = i + 1; // 0th index is 1st place, 1st index is 2nd place, etc.
            result.bIsValid = true;

            if (Entry->PlayerNameTextBlock &&
                MemoryHelpers::SafeRead4Bytes(reinterpret_cast<uintptr_t>(Entry->PlayerNameTextBlock), &d, &df))
            {
                // Get the raw FText from the UI element
                // (UCommonTextBlock inherits GetText() from UTextBlock)
                SDK::FText rawFText = Entry->PlayerNameTextBlock->GetText();

                // Convert FText to FString safely via the Engine's Kismet Library
                SDK::FString stringName = SDK::UKismetTextLibrary::Conv_TextToString(rawFText);

                result.PlayerName = stringName.ToWString();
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
        // Get the GameMode
        SDK::AMarbleRaceGameMode* GameMode = GetMarbleGameMode();
        if (!GameMode) return "";

        // Ask the Engine for the finished marble at position 1
        SDK::AMarble* FirstPlaceMarble = GameMode->FindMarbleAtPosition(1);
        return ExtractMarbleNameUtf8(FirstPlaceMarble);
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
