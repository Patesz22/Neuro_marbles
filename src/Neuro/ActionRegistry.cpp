#include "Neuro/ActionRegistry.h"
#include "Gamemodes/GameModes.h"
#include "Core/Common.h"

void RegisterAStage(EActionRegistry operation, ENeuroState targetStage, NeuroMarbles& client)
{
	auto appendRadioIfEnabled = [](std::vector<NeuroIXWebsocket::Action>& list)
	{
		if (Audio_Radio::actSetRadioStation)
		{
			list.push_back(*Audio_Radio::actSetRadioStation);
		}
	};

	auto unregisterStageActions = [&](std::vector<std::string> names)
	{
		if (Audio_Radio::actSetRadioStation)
		{
			names.push_back("set_radio_station");
		}
		client.sendUnregisterActions(names);
	};

	switch (targetStage)
	{
	case STAGE_Welcome_Continue:
		if (operation == EActionRegistry::Register)
			client.sendRegisterActions({ Mode_Menu::actContinue });
		else
			client.sendUnregisterActions({ "click_welcome_continue" });
		break;

	case STAGE_Gamemode_Select:
		if (operation == EActionRegistry::Register)
		{
			std::vector<NeuroIXWebsocket::Action> actionsToRegister = { Mode_Menu::actSelectRace }; // other gamemodes's actions here
			appendRadioIfEnabled(actionsToRegister);
			client.sendRegisterActions(actionsToRegister);
		}
		else
		{
			unregisterStageActions({ "select_race_mode" });
		}
		break;

	case STAGE_Race_Map_Select:
		if (operation == EActionRegistry::Register)
		{
			if (Mode_Race::AreCommunitySearchActionsReady())
			{
				std::vector<NeuroIXWebsocket::Action> actionsToRegister = {
					Mode_Race::actRaceRandomMap,
					*Mode_Race::actSwitchRaceCategory,
					*Mode_Race::actSearchCommunityMaps,
					Mode_Race::actMenuGoBack
				};
				const bool bSelectIndexReady = Mode_Race::AreCommunitySelectIndexActionReady() && Mode_Race::actSelectCommunityMapIndex;
				if (bSelectIndexReady)
				{
					actionsToRegister.push_back(*Mode_Race::actSelectCommunityMapIndex);
				}
				appendRadioIfEnabled(actionsToRegister);
				client.sendRegisterActions(actionsToRegister);
				Mode_Race::SetCommunitySearchActionsRegistered(true);
				Mode_Race::SetCommunitySelectIndexActionRegistered(bSelectIndexReady);
			}
			else
			{
				std::vector<NeuroIXWebsocket::Action> actionsToRegister = {
					Mode_Race::actRaceRandomMap,
					*Mode_Race::actSwitchRaceCategory,
					Mode_Race::actMenuGoBack
				};
				appendRadioIfEnabled(actionsToRegister);
				client.sendRegisterActions(actionsToRegister);
				Mode_Race::SetCommunitySearchActionsRegistered(false);
				Mode_Race::SetCommunitySelectIndexActionRegistered(false);
			}
		}
		else
		{
			unregisterStageActions({ "randomize_race_map", "switch_race_category", "search_community_maps", "select_community_map_index", "select_community_map", "menu_go_back" });
			Mode_Race::SetCommunitySearchActionsRegistered(false);
			Mode_Race::SetCommunitySelectIndexActionRegistered(false);
		}
		break;

	case STAGE_Race_Lobby_Start:
		if (operation == EActionRegistry::Register)
		{
			std::vector<NeuroIXWebsocket::Action> actionsToRegister = { Mode_Race::actRaceStartLobby, Mode_Race::actMenuGoBack };
			appendRadioIfEnabled(actionsToRegister);
			client.sendRegisterActions(actionsToRegister);
		}
		else
		{
			unregisterStageActions({ "race_start_lobby", "menu_go_back" });
		}
		break;

	case STAGE_Race_Game_Joining:
		if (operation == EActionRegistry::Register)
		{
			if (Mode_Race::AreRaceJoinActionsReady())
			{
				std::vector<NeuroIXWebsocket::Action> actionsToRegister = { Mode_Race::actRaceJoinGame };
				appendRadioIfEnabled(actionsToRegister);
				client.sendRegisterActions(actionsToRegister);
			}
		}
		else
		{
			unregisterStageActions({ "race_join_game" });
			Mode_Race::SetRaceJoinActionsRegistered(false);
		}
		break;

	case STAGE_Race_Game_Waiting:
		if (operation == EActionRegistry::Register)
		{
			std::vector<NeuroIXWebsocket::Action> actionsToRegister = { Mode_Race::actRaceStartGame, *Mode_Race::actRaceGetJoinedPlayers, *Mode_Race::actKickPlayer };
			appendRadioIfEnabled(actionsToRegister);
			client.sendRegisterActions(actionsToRegister);
		}
		else
		{
			unregisterStageActions({ "race_start_game", "get_joined_players", "kick_player" });
		}
		break;

	case STAGE_Race_Game_Started:
		if (operation == EActionRegistry::Register)
		{
			if (Mode_Race::AreRaceStartedActionsReady())
			{
				std::vector<NeuroIXWebsocket::Action> actionsToRegister = {
					Mode_Race::actRaceFocusFirst,
					Mode_Race::actRaceFocusSecond,
					Mode_Race::actRaceFocusThird,
					Mode_Race::actRaceFocusRandom
				};
				if (Mode_Race::actRaceFocusPlayer) actionsToRegister.push_back(*Mode_Race::actRaceFocusPlayer);
				if (Mode_Race::actSetGlobalGravity) actionsToRegister.push_back(*Mode_Race::actSetGlobalGravity);
				if (Mode_Race::actSetMarbleMass) actionsToRegister.push_back(*Mode_Race::actSetMarbleMass);
				if (Mode_Race::actSetMarbleSize) actionsToRegister.push_back(*Mode_Race::actSetMarbleSize);
				if (Mode_Race::actSetCameraDistance) actionsToRegister.push_back(*Mode_Race::actSetCameraDistance);
				appendRadioIfEnabled(actionsToRegister);
				client.sendRegisterActions(actionsToRegister);
			}
		}
		else
		{
			unregisterStageActions({
				"race_focus_first_place",
				"race_focus_second_place",
				"race_focus_third_place",
				"race_focus_random_player",
				"race_focus_player",
				"set_global_gravity",
				"set_marble_mass",
				"set_marble_size",
				"set_camera_distance"
			});
			Mode_Race::SetRaceStartedActionsRegistered(false);
		}
		break;

	case STAGE_Race_Game_At_Results:
		if (operation == EActionRegistry::Register)
		{
			if (!Mode_Race::IsExitToMenuPending())
			{
				std::vector<NeuroIXWebsocket::Action> actionsToRegister = { Mode_Race::actResultMainMenu, Mode_Race::actResultNextRandomMap };
				appendRadioIfEnabled(actionsToRegister);
				client.sendRegisterActions(actionsToRegister);
			}
		}
		else
		{
			unregisterStageActions({ "result_exit_race_menu", "result_next_random_map" });
		}
		break;
	}
}

void RegisterAnAction(EActionRegistry operation, ENeuroState previousStage, ENeuroState currentStage, NeuroMarbles& client)
{
	if (operation == EActionRegistry::Unregister)
	{
		// Because only one state is ever active at a time, we ONLY need to 
		// unregister the stage we are leaving (previousStage).
		if (previousStage != static_cast<ENeuroState>(-1))
		{
			RegisterAStage(EActionRegistry::Unregister, previousStage, client);
		}
	}
	else if (operation == EActionRegistry::Register)
	{
		// Always register the new stage we are entering
		RegisterAStage(EActionRegistry::Register, currentStage, client);
	}
}