#include "Gamemodes/Menu/Menu.h"
#include "Gamemodes/GameModes.h"

extern ENeuroState lastState;

namespace Mode_Menu 
{
    // Define Menu-specific actions
    nlohmann::json empty_schema;
    NeuroIXWebsocket::Action actContinue("click_welcome_continue", "Click to bypass the promo screen!", empty_schema);
    NeuroIXWebsocket::Action actSelectRace("select_race_mode", "Select the standard Race Game Mode!", empty_schema);

    // NeuroIXWebsocket::Action actSelectRoyale("select_royale_mode", "Select the Royale Game Mode!", empty_schema);

    void ProcessAction(NeuroMarbles& client, MarblesGameState& state, const PendingAction& action)
    {
        bool bSuccess = false;
        std::string resp = "That's not a valid move for this state!";

        if (action.ActionName == "menu_go_back")
        {
            if (Mode_Menu::ClickGenericButton("BackButton"))
            {
                Logger::Printf("[Action]: STAGE 1: Back button pressed.\n");
                lastState = state.CurrentState.load(std::memory_order_acquire);
                state.CurrentState.store(STAGE_Gamemode_Select, std::memory_order_release);
                bSuccess = true;
                resp = "Returning to the gamemode selection screen!";
            }
            else
            {
                resp = "Could not find the back button.";
            }

            if (action.HasNeuroResponse)
            {
                client.sendActionResultById(action.ResponseId, bSuccess, resp);
            }
            return;
        }

        const ENeuroState currentState = state.CurrentState.load(std::memory_order_acquire);
        switch (currentState)
        {
        default:
            std::cout << "Could not find a valid case for this action: " << action.ActionName << std::endl;
            break;

        case STAGE_Welcome_Continue:
            if (action.ActionName == "click_welcome_continue")
            {
                if (ClickGenericButton("ContinueButton"))
                {
                    Logger::Printf("[Action]: Gamemode selection!\n");
                    state.CurrentState.store(STAGE_Gamemode_Select, std::memory_order_release);
                    bSuccess = true;
                    resp = "We are continuing to the main menu!";
                }
                else
                {
                    resp = "Could not find the continue button yet.";
                }
            }
            break;

        case STAGE_Gamemode_Select:
            if (action.ActionName == "select_race_mode")
            {
                if (SelectExperienceCard("Race"))
                {
                    Logger::Printf("[Action]: STAGE 2: Race mode selected.\n");
                    state.CurrentState.store(STAGE_Race_Map_Select, std::memory_order_release);
                    bSuccess = true;
                    resp = "Selected Race mode!";
                }
                else
                {
                    resp = "Could not select Race mode yet.";
                }
            }
            break;
        }

        if (action.HasNeuroResponse)
        {
            client.sendActionResultById(action.ResponseId, bSuccess, resp);
        }
    }

    void ProcessIdle(NeuroMarbles& client, MarblesGameState& state, int searchTick)
    {
        const ENeuroState currentState = state.CurrentState.load(std::memory_order_acquire);
        if (currentState != lastState)
        {
            RegisterAnAction(EActionRegistry::Unregister, lastState, currentState, client);
            RegisterAnAction(EActionRegistry::Register, lastState, currentState, client);

            switch (currentState)
            {
            case STAGE_Welcome_Continue:
                client.sendContext("We are currently on the title screen. Use your action to click continue and get us to the main menu!", true);
                break;

            case STAGE_Gamemode_Select:
                client.sendContext("We are at the game mode selection screen. Please select the gamemode for chat to play!", true);
                break;
            }

            lastState = currentState;
        }
    }

}

