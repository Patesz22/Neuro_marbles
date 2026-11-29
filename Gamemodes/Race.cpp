#pragma once
#include "GameModes.h"
#include "main.h"
#include "Menu.h"
#include "Race.h"
#include "misc.h"

extern ENeuroState lastState;

namespace Mode_Race
{

	static int joinedPlayers = 0;
	static bool lobbyFull = false;
	static bool joinableSent = false;
	static int maxLobbySize = -1;
	static bool bIsWaitingForResults = false;
	static bool sentFinished1st = false;

	static std::wstring currentObservedLeader = L"";
	static std::wstring previousLeader = L"";
	static int consecutiveLeaderSeconds = 0;
	static std::wstring lastAnnouncedLeader = L"";
	static int lastAnnouncementTick = 0;
	static int lastDeadCount = 0;

	static std::chrono::steady_clock::time_point raceCommentaryReadyTime{};
	static std::chrono::steady_clock::time_point raceFocusActionsReadyTime{};
	static bool raceFocusActionsRegistered = false;
	static int raceFinishStep = 0;
	static std::chrono::steady_clock::time_point raceFinishStepTime{};

	bool AreRaceFocusActionsReady()
	{
		return raceFocusActionsRegistered;
	}

	// Race-Specific Neuro Actions
	nlohmann::json empty_schema;
	NeuroIXWebsocket::Action actMenuGoBack("menu_go_back", "Go back to the gamemode selection menu screen.", empty_schema);

	NeuroIXWebsocket::Action actRaceRandomMap("randomize_race_map", "Pick a random track to race on!", empty_schema);
	NeuroIXWebsocket::Action actRaceStartLobby("race_start_lobby", "Start the lobby so players can join!", empty_schema);
	NeuroIXWebsocket::Action actRaceJoinGame("race_join_game", "Spawn your own marble into the race!", empty_schema);
	NeuroIXWebsocket::Action actRaceStartGame("race_start_game", "Start the race on the current map once chat has finished joining or the lobby is full.", empty_schema);

	NeuroIXWebsocket::Action actRaceFocusFirst("race_focus_first_place", "Focus the first place player in view", empty_schema);
	NeuroIXWebsocket::Action actRaceFocusSecond("race_focus_second_place", "Focus the second place player in view", empty_schema);
	NeuroIXWebsocket::Action actRaceFocusThird("race_focus_third_place", "Focus the third place player in view", empty_schema);
	NeuroIXWebsocket::Action actRotateCamera("rotate_cam", "Rotate the camera so chat can see better", empty_schema);
	NeuroIXWebsocket::Action actResultMainMenu("result_exit_race_menu", "Exit to main menu after seeing the results.", empty_schema);
	NeuroIXWebsocket::Action actResultNextRandomMap("result_next_random_map", "Start the next map, randomly", empty_schema);

	static void ResetRaceSessionState(MarblesGameState& state, bool bResetMaxLobbySize)
	{
		joinedPlayers = 0;
		lobbyFull = false;
		joinableSent = false;
		if (bResetMaxLobbySize)
			maxLobbySize = -1;
		bIsWaitingForResults = false;
		sentFinished1st = false;
		currentObservedLeader = L"";
		previousLeader = L"";
		consecutiveLeaderSeconds = 0;
		lastAnnouncedLeader = L"";
		lastAnnouncementTick = 0;
		lastDeadCount = 0;
		raceCommentaryReadyTime = {};
		raceFocusActionsReadyTime = {};
		raceFocusActionsRegistered = false;
		raceFinishStep = 0;
		raceFinishStepTime = {};
		state.ActiveMassModifiers.clear();
		state.ActiveSizeModifiers.clear();
		state.IsGravityModified = false;
		ResetCachedRacePointers();
	}

	static void ClearCooldown(const char* cooldownKey)
	{
		std::lock_guard<std::mutex> cdLock(GetGlobalCooldownsMutex());
		GetGlobalCooldowns().erase(cooldownKey);
	}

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
				ResetRaceSessionState(state, true);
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

		case STAGE_Race_Map_Select:
		{
			if (action.ActionName == "randomize_race_map")
			{
				std::string mapName = Mode_Menu::ClickRandomizeButton();
				if (!mapName.empty())
				{
					Logger::Printf("[Action]: STAGE 3: Map selected: %s\n", mapName.c_str());
					state.CurrentState.store(STAGE_Race_Lobby_Start, std::memory_order_release);
					client.sendContext("Map selected: " + mapName, false);
					bSuccess = true;
					resp = "Spinning the wheel for a random map!";
				}
				else
				{
					resp = "Could not find the randomize map button yet.";
				}
			}
			break;
		}

		case STAGE_Race_Lobby_Start:
			if (action.ActionName == "race_start_lobby")
			{
				maxLobbySize = Mode_Menu::GetMaxLobbySize();
				Logger::Printf("[Action] Lobby size is: %d\n", maxLobbySize);

				if (StartRaceMatch())
				{
					Logger::Printf("[Action]: STAGE 4: Start initiated! Entering match...\n");
					Logger::Printf("[Action] Waiting for map to load...\n");
					ResetRaceSessionState(state, false);
					state.CurrentState.store(STAGE_Race_Game_Joining, std::memory_order_release);

					bSuccess = true;
					resp = "Opening the lobby!";
				}
				else
				{
					resp = "Could not start the race lobby yet.";
				}
			}
			break;

		case STAGE_Race_Game_Joining:
			if (action.ActionName == "race_join_game")
			{
				if (!IsRaceJoinable())
				{
					resp = "The race has not finished loading yet, please wait a bit.";
					bSuccess = false;
				}
				else if (PressInGameButton("JoinButton"))
				{
					Logger::Printf("[Action]: STAGE 5: Neuro joined the game!\n");
					state.CurrentState.store(STAGE_Race_Game_Waiting, std::memory_order_release);
					sentFinished1st = false;
					currentObservedLeader = L"";
					previousLeader = L"";
					consecutiveLeaderSeconds = 0;
					lastAnnouncedLeader = L"";
					lastAnnouncementTick = 0;
					bSuccess = true;
					resp = "I have joined the race!";
				}
				else
				{
					resp = "Could not find the Join button yet.";
					bSuccess = false;
				}
			}
			break;

		case STAGE_Race_Game_Waiting:
			if (action.ActionName == "race_start_game")
			{
				if (PressInGameButton("StartButton"))
				{
					const auto now = std::chrono::steady_clock::now();
					state.CurrentState.store(STAGE_Race_Game_Started, std::memory_order_release);
					raceCommentaryReadyTime = now + std::chrono::seconds(10);
					raceFocusActionsReadyTime = now + std::chrono::seconds(11);
					raceFocusActionsRegistered = false;
					TurnCamera();
					bSuccess = true;
					resp = "I have started the race! Let's roll!";
				}
				else
				{
					resp = "Could not find the Start button yet.";
				}
			}
			else if (action.ActionName == "get_joined_players")
			{
				int requestedAmount = 10; // Default fallback

				if (!action.RawData.empty())
				{
					try
					{
						nlohmann::json parsedData = nlohmann::json::parse(action.RawData);
						if (parsedData.is_string())
						{
							parsedData = nlohmann::json::parse(parsedData.get<std::string>());
						}

						if (parsedData.is_object() && parsedData.contains("amount") && parsedData["amount"].is_number_integer())
						{
							requestedAmount = parsedData["amount"].get<int>();
						}
					}
					catch (const std::exception& e)
					{
						Logger::Printf("[DEBUG] JSON Parse Error in get_joined_players: %s\n", e.what());
					}
				}

				bool bGotPlayers = false;
				std::string playersList = GetJoinedPlayers(requestedAmount, &bGotPlayers);
				Logger::Printf("[Action]: Fetched %d joined players (ok=%d): %s\n", requestedAmount, bGotPlayers ? 1 : 0, playersList.c_str());

				if (bGotPlayers)
				{
					std::string tmp = "Joined players: ";
					tmp.append(playersList);
					client.sendContext(tmp, false);
					bSuccess = true;
					resp = "Fetched the requested joined players.";
				}
				else
				{
					resp = playersList;
				}
			}
			else if (action.ActionName == "kick_player")
			{
				try
				{
					nlohmann::json parsedData = nlohmann::json::parse(action.RawData);
					if (parsedData.is_string()) parsedData = nlohmann::json::parse(parsedData.get<std::string>());

					std::string requestedUsername = parsedData["username"].get<std::string>();

					SDK::AMarbleRaceGameMode* ActiveGameMode = GetMarbleGameMode();
					if (ActiveGameMode)
					{
						std::wstring wUsername = Utf8ToWide(requestedUsername);
						if (wUsername.empty())
						{
							ClearCooldown("kick_cooldown");
							resp = "Invalid username encoding.";
						}
						else
						{
							SDK::FString ueUsername(wUsername.c_str());

							ActiveGameMode->KickPlayer(ueUsername, ueUsername);
							Logger::Printf("[Action]: Kicked player: %s\n", requestedUsername.c_str());
							bSuccess = true;
							resp = "Kicked " + requestedUsername + " from the race!";
						}
					}
					else
					{
						ClearCooldown("kick_cooldown");
						Logger::Printf("[Action]: Could not find active GameMode to kick player: %s\n", requestedUsername.c_str());
						resp = "Could not find active race game mode to kick player.";
					}
				}
				catch (const std::exception& e)
				{
					ClearCooldown("kick_cooldown");
					Logger::Printf("[DEBUG] JSON Parse Error in kick_player execution: %s\n", e.what());
					resp = "Failed to parse kick_player arguments.";
				}
			}
			break;

		case STAGE_Race_Game_Started:
		{
			SDK::AMarbleRaceGameMode* GameMode = GetMarbleGameMode();
			if (GameMode && GameMode->bRaceFinished)
			{
				state.CurrentState.store(STAGE_Race_Game_Finished, std::memory_order_release);
				raceFinishStep = 0;
				resp = "The race has already finished!";
				break;
			}

			if (action.ActionName == "race_focus_first_place" ||
				action.ActionName == "race_focus_second_place" ||
				action.ActionName == "race_focus_third_place")
			{
				if (!raceFocusActionsRegistered)
				{
					resp = "The race is still starting! Wait until the countdown finishes before focusing players.";
					break;
				}

				if (action.ActionName == "race_focus_first_place")
				{
					PressKey('1');
					std::string tmp = "Currently viewing ";
					tmp.append(GetSpectatedPlayerName());
					client.sendContext(tmp, false);
					bSuccess = true;
					resp = "I am currently watching first place. Let's cheer for them!";
				}
				else if (action.ActionName == "race_focus_second_place")
				{
					PressKey('2');
					std::string tmp = "Currently viewing ";
					tmp.append(GetSpectatedPlayerName());
					client.sendContext(tmp, false);
					bSuccess = true;
					resp = "I am currently watching second place. Let's cheer for them!";
				}
				else
				{
					PressKey('3');
					std::string tmp = "Currently viewing ";
					tmp.append(GetSpectatedPlayerName());
					client.sendContext(tmp, false);
					bSuccess = true;
					resp = "I am currently watching third place. Let's cheer for them!";
				}
			}
			else if (action.ActionName == "set_global_gravity")
			{
				try
				{
					nlohmann::json parsedData = nlohmann::json::parse(action.RawData);
					if (parsedData.is_string())
					{
						parsedData = nlohmann::json::parse(parsedData.get<std::string>());
					}

					double requestedAmount = parsedData["amount"].get<double>();
					int requestedDuration = parsedData["duration"].get<int>();

					bool bGravityApplied = false;
					float previousGravity = ApplyGravity(static_cast<float>(requestedAmount), &bGravityApplied);

					if (bGravityApplied)
					{
						if (!state.IsGravityModified)
						{
							state.OriginalGravityZ = previousGravity;
						}

						state.IsGravityModified = true;
						state.GravityResetTime = std::chrono::steady_clock::now() + std::chrono::seconds(requestedDuration);
						bSuccess = true;
						resp = "Global gravity has been altered successfully!";
					}
					else
					{
						ClearCooldown("gravity_cooldown");
						resp = "Could not find WorldSettings to apply gravity.";
					}
				}
				catch (const std::exception& e)
				{
					ClearCooldown("gravity_cooldown");
					Logger::Printf("[DEBUG] JSON Parse Error in race.cpp: %s\n", e.what());
					resp = "Failed to apply gravity.";
				}
			}
			else if (action.ActionName == "set_marble_mass")
			{
				try
				{
					nlohmann::json parsedData = nlohmann::json::parse(action.RawData);
					if (parsedData.is_string()) parsedData = nlohmann::json::parse(parsedData.get<std::string>());

					std::string requestedUsername = parsedData["username"].get<std::string>();
					double requestedAmount = parsedData["amount"].get<double>();

					SDK::AMarble* TargetMarble = FindMarble(requestedUsername);

					if (TargetMarble)
					{
						const auto resetTime = std::chrono::steady_clock::now() + std::chrono::seconds(15);
						bool bUpdatedExisting = false;
						for (auto& existing : state.ActiveMassModifiers)
						{
							if (existing.MarblePtr == TargetMarble)
							{
								existing.ResetTime = resetTime;
								bUpdatedExisting = true;
								break;
							}
						}

						if (!bUpdatedExisting)
						{
							float startingMass = 37.88f;
							if (TargetMarble->PrimitiveRootComponent)
							{
								startingMass = TargetMarble->PrimitiveRootComponent->GetMass();
							}
							state.ActiveMassModifiers.push_back({
								TargetMarble,
								startingMass,
								resetTime
								});
						}

						TargetMarble->SetMassInKgs(static_cast<float>(requestedAmount));
						Logger::Printf("[Action]: Set %s's mass to %.2f\n", requestedUsername.c_str(), requestedAmount);
						bSuccess = true;
						resp = "Changed the mass for " + requestedUsername + "!";
					}
					else
					{
						ClearCooldown("mass_cooldown");
						Logger::Printf("[Action]: Could not find marble for user: %s\n", requestedUsername.c_str());
						resp = "Could not find an active marble for user '" + requestedUsername + "'.";
					}
				}
				catch (const std::exception& e)
				{
					ClearCooldown("mass_cooldown");
					Logger::Printf("[DEBUG] JSON Parse Error in set_marble_mass execution: %s\n", e.what());
					resp = "Failed to parse set_marble_mass arguments.";
				}
			}
			else if (action.ActionName == "set_marble_size")
			{
				try
				{
					nlohmann::json parsedData = nlohmann::json::parse(action.RawData);
					if (parsedData.is_string()) parsedData = nlohmann::json::parse(parsedData.get<std::string>());

					std::string requestedUsername = parsedData["username"].get<std::string>();
					double requestedAmount = parsedData["amount"].get<double>();

					SDK::AMarble* TargetMarble = FindMarble(requestedUsername);

					if (TargetMarble)
					{
						const auto resetTime = std::chrono::steady_clock::now() + std::chrono::seconds(20);
						bool bUpdatedExisting = false;
						for (auto& existing : state.ActiveSizeModifiers)
						{
							if (existing.MarblePtr == TargetMarble)
							{
								existing.ResetTime = resetTime;
								bUpdatedExisting = true;
								break;
							}
						}

						if (!bUpdatedExisting)
						{
							const float originalScale = TargetMarble->GetActorScale3D().X;
							state.ActiveSizeModifiers.push_back(MarblesGameState::ActiveSizeModifier{
								TargetMarble,
								originalScale > 0.0f ? originalScale : 1.0f,
								resetTime
								});
						}

						SDK::FVector newScale;
						newScale.X = static_cast<float>(requestedAmount);
						newScale.Y = static_cast<float>(requestedAmount);
						newScale.Z = static_cast<float>(requestedAmount);

						TargetMarble->SetActorScale3D(newScale);
						Logger::Printf("[Action]: Set %s's size to %.2f\n", requestedUsername.c_str(), requestedAmount);
						bSuccess = true;
						resp = "Changed size for " + requestedUsername + "!";
					}
					else
					{
						ClearCooldown("size_cooldown");
						Logger::Printf("[Action]: Could not find marble for user: %s\n", requestedUsername.c_str());
						resp = "Could not find an active marble for user '" + requestedUsername + "'.";
					}
				}
				catch (const std::exception& e)
				{
					ClearCooldown("size_cooldown");
					Logger::Printf("[DEBUG] JSON Parse Error in set_marble_size execution: %s\n", e.what());
					resp = "Failed to parse set_marble_size arguments.";
				}
			}
			break;
		}

		case STAGE_Race_Game_Finished:
			resp = "The race is currently finishing.";
			break;

		case STAGE_Race_Game_At_Results:
			if (action.ActionName == "result_exit_race_menu")
			{
				if (ClickReturnToRaceMenu())
				{
					ResetRaceSessionState(state, true);
					state.CurrentState.store(STAGE_Race_Map_Select, std::memory_order_release);
					bSuccess = true;
					resp = "I have exited to the main menu.";
				}
				else
				{
					resp = "Could not find the main menu button.";
				}
			}
			else if (action.ActionName == "result_next_random_map")
			{
				if (ClickNextRandomTrack())
				{
					ResetRaceSessionState(state, false);
					state.CurrentState.store(STAGE_Race_Game_Joining, std::memory_order_release);
					bSuccess = true;
					resp = "Starting the next race...";
				}
				else
				{
					resp = "Could not find the next random track button.";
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

		if ((currentState == STAGE_Race_Game_Joining) && IsRaceJoinable() && !joinableSent)
		{
			client.sendContext("The race has loaded, the lobby is joinable!", false);
			joinableSent = true;
		}

		if ((currentState == STAGE_Race_Game_Waiting) && !lobbyFull)
		{
			int totalJoined = GetRaceTotalPlayerCount();
			if ((joinedPlayers + 1) <= totalJoined)
			{
				char buffer[256];
				if (maxLobbySize > 0)
					snprintf(buffer, sizeof(buffer), "Chat is joining... %d have joined out of %d.", totalJoined, maxLobbySize);
				else
					snprintf(buffer, sizeof(buffer), "Chat is joining... %d have joined.", totalJoined);

				client.sendContext(std::string(buffer), false);
				joinedPlayers = totalJoined;
			}
			if (maxLobbySize > 0 && joinedPlayers >= maxLobbySize && !lobbyFull)
			{
				client.sendContext("The lobby is full! Please start the map!", false);
				lobbyFull = true;
			}
		}

		////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
		//          Checking modifier expirations (on GameThread)
		//

		if (state.IsGravityModified)
		{
			if (std::chrono::steady_clock::now() >= state.GravityResetTime)
			{
				ApplyGravity(state.OriginalGravityZ);
				state.IsGravityModified = false;

				std::cout << "[Action]: Gravity duration expired. Reset to normal " << state.OriginalGravityZ << std::endl;
			}
		}

		for (auto it = state.ActiveMassModifiers.begin(); it != state.ActiveMassModifiers.end(); )
		{
			if (std::chrono::steady_clock::now() >= it->ResetTime)
			{
				int32_t d; float df;
				if (it->MarblePtr && MemoryHelpers::SafeRead4Bytes(reinterpret_cast<uintptr_t>(it->MarblePtr), &d, &df))
				{
					it->MarblePtr->SetMassInKgs(it->OriginalMass);
					std::cout << "[Action]: Marble mass duration expired. Reset to original " << it->OriginalMass << std::endl;
				}

				it = state.ActiveMassModifiers.erase(it);
			}
			else
			{
				++it;
			}
		}

		for (auto it = state.ActiveSizeModifiers.begin(); it != state.ActiveSizeModifiers.end(); )
		{
			if (std::chrono::steady_clock::now() >= it->ResetTime)
			{
				int32_t d; float df;
				if (it->MarblePtr && MemoryHelpers::SafeRead4Bytes(reinterpret_cast<uintptr_t>(it->MarblePtr), &d, &df))
				{
					SDK::FVector normalScale;
					normalScale.X = it->OriginalScale;
					normalScale.Y = it->OriginalScale;
					normalScale.Z = it->OriginalScale;

					it->MarblePtr->SetActorScale3D(normalScale);
					std::cout << "[Action]: Marble size duration expired. Reset to original " << it->OriginalScale << std::endl;
				}

				it = state.ActiveSizeModifiers.erase(it);
			}
			else
			{
				++it;
			}
		}

		//
		//
		////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

		if (currentState != lastState)
		{
			RegisterAnAction(EActionRegistry::Unregister, lastState, currentState, client);
			RegisterAnAction(EActionRegistry::Register, lastState, currentState, client);

			switch (currentState)
			{
			case STAGE_Race_Map_Select:
				client.sendContext("We need to pick a track to race on. Let's make it random! Or, if you changed your mind, you can go back to mode selection.", true);
				break;
			case STAGE_Race_Lobby_Start:
				client.sendContext("The track has been selected. Start the lobby so chat can join, or go back if you want a different map!", true);
				break;
			case STAGE_Race_Game_Joining:
				client.sendContext("The lobby is opening... Chat can join by typing !play in chat! Don't forget to join the game yourself!", true);
				break;
			case STAGE_Race_Game_At_Results:
				client.sendContext("The race results are on screen. Would you like to return to menu or play another random map?", true);
				break;
			}

			lastState = currentState;
		}


		switch (currentState)
		{
		case STAGE_Race_Game_Started:
		{
			const auto now = std::chrono::steady_clock::now();
			if (now < raceCommentaryReadyTime)
			{
				break;
			}

			if (!raceFocusActionsRegistered && now >= raceFocusActionsReadyTime)
			{
				client.sendRegisterActions({ actRaceFocusFirst, actRaceFocusSecond, actRaceFocusThird });
				client.sendContext("The race has started! You can now use the focus player actions (race_focus_first_place, race_focus_second_place, race_focus_third_place) to spectate 1st, 2nd, or 3rd place.", true);
				raceFocusActionsRegistered = true;
			}

			int totalPlayers = GetRaceTotalPlayerCount();
			if (!bIsWaitingForResults && totalPlayers > 0 && ((GetRaceFinishedPlayerCount() + GetRaceDeadPlayerCount()) == totalPlayers))
			{
				state.CurrentState.store(STAGE_Race_Game_Finished, std::memory_order_release);
				raceFinishStep = 0;
				break;
			}

			if (!sentFinished1st)
			{
				std::string firstplace = GetFirstPlaceFinishedPlayer();
				if (!firstplace.empty())
				{
					std::string tmp = "We have a first place finisher: ";
					tmp.append(firstplace);
					client.sendContext(tmp, false);
					sentFinished1st = true;
				}
			}

			if (searchTick % 100 == 0)
			{
				int currentDead = GetRaceDeadPlayerCount();

				// MASS CARNAGE
				if (currentDead - lastDeadCount >= 5 && (searchTick - lastAnnouncementTick) > 200)
				{
					char buffer[256];
					snprintf(buffer, sizeof(buffer),
						"%d marbles were just eliminated all at once!",
						(currentDead - lastDeadCount));

					client.sendContext(std::string(buffer), true);

					lastAnnouncementTick = searchTick;
					lastDeadCount = currentDead;
				}
				else
				{
					lastDeadCount = currentDead;

					// LEAD CHANGES & BATTLES
					std::vector<RaceResult> topPlayers = ExtractLiveScoreboard(10);

					if (!topPlayers.empty() && topPlayers[0].bIsValid)
					{
						std::wstring polledLeader = topPlayers[0].PlayerName;

						if (polledLeader == currentObservedLeader)
						{
							consecutiveLeaderSeconds++;
						}
						else
						{
							previousLeader = currentObservedLeader;
							currentObservedLeader = polledLeader;
							consecutiveLeaderSeconds = 1;
						}

						if (consecutiveLeaderSeconds >= 3 &&
							currentObservedLeader != lastAnnouncedLeader &&
							(searchTick - lastAnnouncementTick) > 50)
						{
							const std::string observedUtf8 = CleanPlayerNameUtf8(currentObservedLeader);
							const std::string previousUtf8 = CleanPlayerNameUtf8(previousLeader);
							char buffer[512];

							if (!previousLeader.empty() && previousLeader != currentObservedLeader)
							{
								snprintf(buffer, sizeof(buffer),
									"%s just overtook %s for 1st place!",
									observedUtf8.c_str(), previousUtf8.c_str());
							}
							else if (topPlayers.size() >= 2 && topPlayers[1].bIsValid)
							{
								const std::string secondUtf8 = CleanPlayerNameUtf8(topPlayers[1].PlayerName);
								snprintf(buffer, sizeof(buffer),
									"%s has broken away from the pack and is leading the race, but %s is chasing right behind them in 2nd!",
									observedUtf8.c_str(), secondUtf8.c_str());
							}
							else
							{
								snprintf(buffer, sizeof(buffer),
									"%s has taken a dominating lead!",
									observedUtf8.c_str());
							}

							client.sendContext(std::string(buffer), false);
							Logger::Printf("[Neuro Context] %s\n", buffer);

							lastAnnouncedLeader = currentObservedLeader;
							lastAnnouncementTick = searchTick;
						}
					}
				}
			}

			if (searchTick % 500 == 0 && totalPlayers > 0)
			{
				const int deadCount = GetRaceDeadPlayerCount();
				const int finishedCount = GetRaceFinishedPlayerCount();
				const int aliveCount = (totalPlayers - deadCount - finishedCount) > 0 ? (totalPlayers - deadCount - finishedCount) : 0;
				char buffer[512];
				snprintf(buffer, sizeof(buffer),
					"There are %d players alive, %d dead players and %d players have already finished.",
					aliveCount, deadCount, finishedCount);
				client.sendContext(std::string(buffer), (searchTick % 1000 != 0));
			}
			break;
		}


		case STAGE_Race_Game_Finished:
		{
			auto now = std::chrono::steady_clock::now();
			if (raceFinishStep == 0)
			{
				raceFinishStepTime = now + std::chrono::seconds(3);
				raceFinishStep = 1;
			}
			else if (raceFinishStep == 1 && now >= raceFinishStepTime)
			{
				ForceProceedToResults();
				Logger::Printf("[Action]: Race finished, continue button pressed.\n");
				raceFinishStepTime = now + std::chrono::seconds(1);
				raceFinishStep = 2;
			}
			else if (raceFinishStep == 2 && now >= raceFinishStepTime)
			{
				std::string top10 = ProcessRaceResults(10);

				std::string msg;
				msg.append("The race has finished. Out of the ");
				msg.append(std::to_string(GetRaceTotalPlayerCount()));
				msg.append(" players, only ");
				msg.append(std::to_string(GetRaceFinishedPlayerCount()));
				msg.append(" players have finished, ");
				msg.append(std::to_string(GetRaceDeadPlayerCount()));
				msg.append(" have died. The top 10 finishers are:\n");
				msg.append(top10);
				client.sendContext(msg, false);

				// Destroy the saved UE pointers
				state.ActiveMassModifiers.clear();
				state.ActiveSizeModifiers.clear();
				state.IsGravityModified = false;

				raceFinishStep = 0;
				state.CurrentState.store(STAGE_Race_Game_At_Results, std::memory_order_release);
			}
			break;
		}


		case STAGE_Race_Game_At_Results:
			AutoScrollRaceResults(searchTick);
			break;
		}
	}


}
