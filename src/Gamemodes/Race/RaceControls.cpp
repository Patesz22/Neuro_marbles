#include "Gamemodes/Race/RaceInternal.h"
#include <algorithm>
#include <cmath>

namespace Mode_Race
{
    using namespace Internal;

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

    namespace
    {
        constexpr float kExtendedSoloSurvivalGraceSeconds = 3600.0f;
        CachedUObject<SDK::AProceduralSurvivalGameMode> g_TrackedSurvivalGameMode;
        float g_OriginalSoloLaunchGraceSeconds = 0.0f;
        bool g_bHasOriginalSoloGrace = false;
        bool g_bSoloGraceExtended = false;
    }

    namespace Internal
    {
        void ResetSurvivalGraceCache()
        {
            g_TrackedSurvivalGameMode.Reset();
            g_OriginalSoloLaunchGraceSeconds = 0.0f;
            g_bHasOriginalSoloGrace = false;
            g_bSoloGraceExtended = false;
        }
    }

    void ConfigureProceduralSurvivalSoloGrace(bool bBeforeRaceStart)
    {
        SDK::AMarbleRaceGameMode* GameMode = GetMarbleGameMode();
        if (!MemoryHelpers::IsValidLiveUObject(GameMode))
            return;

        SDK::UClass* survivalModeClass = SDK::AProceduralSurvivalGameMode::StaticClass();
        if (!survivalModeClass || !GameMode->IsA(survivalModeClass))
            return;

        auto* survivalMode = static_cast<SDK::AProceduralSurvivalGameMode*>(GameMode);
        if (g_TrackedSurvivalGameMode.GetIfValid() != survivalMode)
        {
            g_TrackedSurvivalGameMode.Store(survivalMode);
            g_OriginalSoloLaunchGraceSeconds = survivalMode->SoloLaunchGraceSeconds;
            g_bHasOriginalSoloGrace = true;
            g_bSoloGraceExtended = false;
        }

        const int joinedCount = survivalMode->PlayersJoined;
        if (joinedCount <= 1)
        {
            if (!g_bSoloGraceExtended ||
                survivalMode->SoloLaunchGraceSeconds < (kExtendedSoloSurvivalGraceSeconds - 1.0f))
            {
                const float previousGrace = survivalMode->SoloLaunchGraceSeconds;
                survivalMode->SoloLaunchGraceSeconds = kExtendedSoloSurvivalGraceSeconds;
                if (!g_bSoloGraceExtended)
                {
                    Logger::Printf(
                        "[Survival] Solo run detected (joined=%d, beforeStart=%d); extended SoloLaunchGraceSeconds from %.2fs to %.0fs to prevent premature solo auto-win.\n",
                        joinedCount,
                        bBeforeRaceStart ? 1 : 0,
                        previousGrace,
                        kExtendedSoloSurvivalGraceSeconds);
                }
                g_bSoloGraceExtended = true;
            }
        }
        else if (g_bSoloGraceExtended && g_bHasOriginalSoloGrace)
        {
            survivalMode->SoloLaunchGraceSeconds = g_OriginalSoloLaunchGraceSeconds;
            g_bSoloGraceExtended = false;
            Logger::Printf(
                "[Survival] Multiplayer lobby detected (joined=%d); restored SoloLaunchGraceSeconds to %.2fs.\n",
                joinedCount,
                g_OriginalSoloLaunchGraceSeconds);
        }
    }

    bool ForceProceedToResults(bool bForceEvenIfAwaiting)
    {
        SDK::URaceWinnerWidgetY2* winnerWidget = FindVisibleRaceWinnerWidget();
        if (!winnerWidget)
            return false;

        CaptureWinnerWidgetResultsSnapshot();

        const bool bContinueReady =
            MemoryHelpers::IsValidLiveUObject(winnerWidget->ContinueButton) &&
            winnerWidget->ContinueButton->GetIsEnabled();

        if (bContinueReady)
        {
            Logger::Printf("[Action Function]: Continue button ready on RaceWinnerWidgetY2; clicking Continue...\n");
            winnerWidget->OnContinueButtonClicked();
            return true;
        }

        if (!bForceEvenIfAwaiting)
        {
            return false;
        }

        Logger::Printf("[Action Function]: Forcing game out of 'Awaiting' state and triggering Continue...\n");
        winnerWidget->SetIsAwaitingMatchResults(false);
        winnerWidget->OnContinueButtonClicked();
        return true;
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
            if (GetResultsScrollIndexRef() >= totalItems || GetResultsScrollIndexRef() < 0)
                GetResultsScrollIndexRef() = 0;

            // Bring the next item into view
            resultsWidget->RaceResultsListView->ScrollIndexIntoView(GetResultsScrollIndexRef());

            GetResultsScrollIndexRef()++;

            // Loop back to the top when it reaches the bottom
            if (GetResultsScrollIndexRef() >= totalItems)
            {
                GetResultsScrollIndexRef() = 0;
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
}
