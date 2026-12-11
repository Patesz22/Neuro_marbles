#pragma once
#include "../GameState.h"
#include "Client/NeuroMarblesClient.h"

// Menu Routing
namespace Mode_Menu
{
    extern NeuroIXWebsocket::Action actContinue;
    extern NeuroIXWebsocket::Action actSelectRace;

    void ProcessAction(NeuroMarbles& client, MarblesGameState& state, const PendingAction& action);
    void ProcessIdle(NeuroMarbles& client, MarblesGameState& state, int searchTick);

    int GetMaxLobbySize();
}

// Race Routing
namespace Mode_Race
{
    extern NeuroIXWebsocket::Action actMenuGoBack;

    extern NeuroIXWebsocket::Action actRaceRandomMap;
    extern NeuroIXWebsocket::Action* actSwitchRaceCategory;
    extern NeuroIXWebsocket::Action* actSearchCommunityMaps;
    extern NeuroIXWebsocket::Action* actSelectCommunityMap;
    extern NeuroIXWebsocket::Action* actSelectCommunityMapIndex;
    extern NeuroIXWebsocket::Action actRaceStartLobby;
    extern NeuroIXWebsocket::Action actRaceJoinGame;
    extern NeuroIXWebsocket::Action actRaceStartGame;
    extern NeuroIXWebsocket::Action actRaceFocusFirst;
    extern NeuroIXWebsocket::Action actRaceFocusSecond;
    extern NeuroIXWebsocket::Action actRaceFocusThird;
    extern NeuroIXWebsocket::Action actRotateCamera;
    extern NeuroIXWebsocket::Action actResultMainMenu;
    extern NeuroIXWebsocket::Action actResultNextRandomMap;

    extern NeuroIXWebsocket::Action* actRaceGetJoinedPlayers;
    extern NeuroIXWebsocket::Action* actSetGlobalGravity;
    extern NeuroIXWebsocket::Action* actSetMarbleMass;
    extern NeuroIXWebsocket::Action* actKickPlayer;
    extern NeuroIXWebsocket::Action* actSetMarbleSize;
    extern NeuroIXWebsocket::Action* actSetCameraDistance;

    void ProcessAction(NeuroMarbles& client, MarblesGameState& state, const PendingAction& action);
    void ProcessIdle(NeuroMarbles& client, MarblesGameState& state, int searchTick);
    void CancelPendingRandomize(NeuroMarbles& client, const std::string& reason);
    void CancelPendingExitToMenu(NeuroMarbles& client, const std::string& reason);
    bool IsExitToMenuPending();
    bool AreRaceJoinActionsReady();
    void SetRaceJoinActionsRegistered(bool bRegistered);
    bool AreRaceStartedActionsReady();
    void SetRaceStartedActionsRegistered(bool bRegistered);
    bool AreCommunitySearchActionsReady();
    void SetCommunitySearchActionsRegistered(bool bRegistered);
    bool AreCommunitySelectIndexActionReady();
    void SetCommunitySelectIndexActionRegistered(bool bRegistered);
}

// Royale Routing
namespace Mode_Royale
{
    void ProcessAction(NeuroMarbles& client, MarblesGameState& state, const PendingAction& action);
    void ProcessIdle(NeuroMarbles& client, MarblesGameState& state, int searchTick);
}

// Enum for the Registry
enum class EActionRegistry
{
    Register,
    Unregister
};

void RegisterAnAction(EActionRegistry operation, ENeuroState previousStage, ENeuroState currentStage,
                      NeuroMarbles& client);
