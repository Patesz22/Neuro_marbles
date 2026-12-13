#include "Gamemodes/Race/RaceStateInternal.h"
#include <cctype>
#include <cmath>

namespace Mode_Race
{
	using namespace Session;

	void ProcessAction(NeuroMarbles& client, MarblesGameState& state, const PendingAction& action)
	{
		bool bSuccess = false;
		std::string resp = "That's not a valid move for this state!";

		if (action.ActionName == "menu_go_back")
		{
			CancelPendingRandomize(client, "Cancelled map selection because we returned to the previous menu.");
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
				if (pendingMapOp != EPendingMapOp::None)
				{
					resp = "A map operation is already in progress, please wait a moment.";
					break;
				}

				Mode_Menu::ERaceMapCategory currentCategory = Mode_Menu::ERaceMapCategory::Standard;
				if (!Mode_Menu::GetCurrentRaceMapCategory(currentCategory))
				{
					resp = "Could not find the active race map selection screen.";
					break;
				}

				if (Mode_Menu::AreRaceMapsReady(currentCategory))
				{
					bSuccess = FinishRandomizeNow(client, state, currentCategory, action, resp);
				}
				else if (Mode_Menu::IsRaceCategoryLoading(currentCategory))
				{
					const auto now = std::chrono::steady_clock::now();
					pendingMapOp = EPendingMapOp::Randomize;
					pendingMapCategory = currentCategory;
					pendingMapAction = action;
					pendingMapMinWaitTime = now;
					pendingMapDeadline = now + std::chrono::seconds(15);

					Logger::Printf("[STAGE 3] Waiting for '%s' map list to finish loading before randomizing...\n",
						Mode_Menu::RaceMapCategoryToString(currentCategory));
					return; // Defer action result until async map load finishes in ProcessIdle
				}
				else
				{
					resp = (currentCategory == Mode_Menu::ERaceMapCategory::Community)
						? "No community maps are currently listed to randomize from. Try searching with search_community_maps or passing an empty query to clear the filter."
						: "No maps are currently loaded in this category.";
				}
			}
			else if (action.ActionName == "switch_race_category")
			{
				if (pendingMapOp != EPendingMapOp::None)
				{
					resp = "A map operation is already in progress, please wait a moment.";
					break;
				}

				Mode_Menu::ERaceMapCategory targetCategory = Mode_Menu::ERaceMapCategory::Standard;
				bool bValidCategory = false;

				if (!action.RawData.empty())
				{
					try
					{
						nlohmann::json parsedData = nlohmann::json::parse(action.RawData);
						if (parsedData.is_string())
						{
							parsedData = nlohmann::json::parse(parsedData.get<std::string>());
						}

						if (parsedData.is_object() && parsedData.contains("category") && parsedData["category"].is_string())
						{
							bValidCategory = Mode_Menu::TryParseRaceMapCategory(parsedData["category"].get<std::string>(), targetCategory);
						}
					}
					catch (const std::exception& e)
					{
						Logger::Printf("[DEBUG] JSON Parse Error in switch_race_category: %s\n", e.what());
					}
				}

				if (!bValidCategory)
				{
					resp = "Invalid 'category'. Must be 'standard', 'laps', or 'community'.";
					break;
				}

				bool bDidSwitch = false;
				if (!Mode_Menu::SwitchToRaceMapCategory(targetCategory, &bDidSwitch))
				{
					resp = std::string("Could not switch to the ") + Mode_Menu::RaceMapCategoryToString(targetCategory) + " map tab.";
					break;
				}

				if (!bDidSwitch && !Mode_Menu::IsRaceCategoryLoading(targetCategory))
				{
					bSuccess = FinishSwitchCategoryNow(client, targetCategory, true, resp);
				}
				else
				{
					const auto now = std::chrono::steady_clock::now();
					pendingMapOp = EPendingMapOp::SwitchCategory;
					pendingMapCategory = targetCategory;
					pendingMapAction = action;
					pendingMapMinWaitTime = bDidSwitch ? (now + std::chrono::milliseconds(250)) : now;
					pendingMapDeadline = now + std::chrono::seconds(12);
					pendingSearchSawLoading = Mode_Menu::IsRaceCategoryLoading(targetCategory);

					Logger::Printf("[STAGE 3] Switching tab to '%s' and waiting for map list...\n",
						Mode_Menu::RaceMapCategoryToString(targetCategory));
					return; // Defer action result until tab switch/load finishes in ProcessIdle
				}
			}
			else if (action.ActionName == "search_community_maps")
			{
				if (pendingMapOp != EPendingMapOp::None)
				{
					resp = "A map operation is already in progress, please wait a moment.";
					break;
				}

				std::string query;
				bool bValidQuery = false;

				if (!action.RawData.empty())
				{
					try
					{
						nlohmann::json parsedData = nlohmann::json::parse(action.RawData);
						if (parsedData.is_string())
						{
							parsedData = nlohmann::json::parse(parsedData.get<std::string>());
						}

						if (parsedData.is_object() && parsedData.contains("query") && parsedData["query"].is_string())
						{
							query = parsedData["query"].get<std::string>();
							bValidQuery = true;
						}
					}
					catch (const std::exception& e)
					{
						Logger::Printf("[DEBUG] JSON Parse Error in search_community_maps: %s\n", e.what());
					}
				}

				if (!bValidQuery)
				{
					resp = "The data format is incorrect. Please provide a string 'query'.";
					break;
				}

				const Mode_Menu::CommunitySearchStartResult searchStart = Mode_Menu::StartCommunityMapSearch(query);
				if (!searchStart.bStarted)
				{
					resp = searchStart.ErrorMessage.empty() ? "Could not start community map search." : searchStart.ErrorMessage;
					break;
				}

				if (searchStart.bCompletedSynchronously)
				{
					bSuccess = FinishCommunitySearchNow(client, resp, searchStart.bWasReset, searchStart.AppliedQuery);
					break;
				}

				const auto now = std::chrono::steady_clock::now();
				pendingMapOp = EPendingMapOp::CommunitySearch;
				pendingMapCategory = Mode_Menu::ERaceMapCategory::Community;
				pendingMapAction = action;
				pendingSearchSawLoading = searchStart.bSawLoading;
				pendingSearchWasReset = searchStart.bWasReset;
				pendingSearchQuery = searchStart.AppliedQuery;
				pendingMapMinWaitTime = now + std::chrono::milliseconds(500);
				pendingMapDeadline = now + std::chrono::seconds(15);

				Logger::Printf("[STAGE 3] Waiting for Community map %s results for '%s'...\n",
					searchStart.bWasReset ? "Latest reset" : "search",
					searchStart.AppliedQuery.c_str());
				return; // Defer action result until search/reset finishes in ProcessIdle
			}
			else if (action.ActionName == "select_community_map")
			{
				if (pendingMapOp != EPendingMapOp::None)
				{
					resp = "A map operation is already in progress, please wait a moment.";
					break;
				}

				std::string mapName;
				if (!action.RawData.empty())
				{
					try
					{
						nlohmann::json parsedData = nlohmann::json::parse(action.RawData);
						if (parsedData.is_string())
						{
							parsedData = nlohmann::json::parse(parsedData.get<std::string>());
						}

						if (parsedData.is_object() && parsedData.contains("map_name") && parsedData["map_name"].is_string())
						{
							mapName = parsedData["map_name"].get<std::string>();
						}
					}
					catch (const std::exception& e)
					{
						Logger::Printf("[DEBUG] JSON Parse Error in select_community_map: %s\n", e.what());
					}
				}

				if (mapName.empty())
				{
					resp = "The data format is incorrect. Please provide a non-empty string 'map_name'.";
					break;
				}

				const Mode_Menu::RandomizeMapResult selRes = Mode_Menu::SelectCommunityMap(mapName);
				if (selRes.bSuccess)
				{
					const std::string summary = FormatSelectedMapSummary(Mode_Menu::ERaceMapCategory::Community, selRes);
					Logger::Printf("[Action]: STAGE 3: %s\n", summary.c_str());
					state.CurrentState.store(STAGE_Race_Lobby_Start, std::memory_order_release);
					client.sendContext(summary, false);
					bSuccess = true;
					resp = "Selected community map: " + selRes.MapName +
						(!selRes.CreatorName.empty() ? (" by " + selRes.CreatorName) : "") + "!";
				}
				else
				{
					resp = selRes.ErrorMessage.empty() ? "Could not select that community map." : selRes.ErrorMessage;
				}
			}
			else if (action.ActionName == "select_community_map_index")
			{
				if (pendingMapOp != EPendingMapOp::None)
				{
					resp = "A map operation is already in progress, please wait a moment.";
					break;
				}

				int requestedIndex = -1;
				bool bValidIndex = false;
				if (!action.RawData.empty())
				{
					try
					{
						nlohmann::json parsedData = nlohmann::json::parse(action.RawData);
						if (parsedData.is_string())
						{
							parsedData = nlohmann::json::parse(parsedData.get<std::string>());
						}

						if (parsedData.is_object() && parsedData.contains("index") && parsedData["index"].is_number_integer())
						{
							requestedIndex = parsedData["index"].get<int>();
							bValidIndex = true;
						}
					}
					catch (const std::exception& e)
					{
						Logger::Printf("[DEBUG] JSON Parse Error in select_community_map_index: %s\n", e.what());
					}
				}

				if (!bValidIndex || requestedIndex < 1)
				{
					resp = "The data format is incorrect. Please provide a positive integer 'index' (1-19).";
					break;
				}

				Mode_Menu::ERaceMapCategory currentCategory = Mode_Menu::ERaceMapCategory::Standard;
				if (!Mode_Menu::GetCurrentRaceMapCategory(currentCategory) || currentCategory != Mode_Menu::ERaceMapCategory::Community)
				{
					SyncCommunitySelectIndexAction(client, 0);
					resp = "Community tab is not currently active. Use switch_race_category with 'community' first.";
					break;
				}

				const size_t totalCount = Mode_Menu::GetFilteredCommunityMapCount();
				if (totalCount == 0)
				{
					SyncCommunitySelectIndexAction(client, totalCount);
					resp = "No community maps are currently listed. Use search_community_maps first.";
					break;
				}

				if (totalCount >= 20)
				{
					SyncCommunitySelectIndexAction(client, totalCount);
					resp = "There are " + std::to_string(totalCount) + " results; you should use random, or search!";
					break;
				}

				if (static_cast<size_t>(requestedIndex) > totalCount)
				{
					resp = "Invalid map index " + std::to_string(requestedIndex) +
						". Please choose a number between 1 and " + std::to_string(totalCount) + ".";
					break;
				}

				const Mode_Menu::RandomizeMapResult selRes =
					Mode_Menu::SelectCommunityMapByIndex(static_cast<size_t>(requestedIndex - 1));
				if (selRes.bSuccess)
				{
					const std::string summary = FormatSelectedMapSummary(Mode_Menu::ERaceMapCategory::Community, selRes);
					Logger::Printf("[Action]: STAGE 3: %s (index=%d)\n", summary.c_str(), requestedIndex);
					state.CurrentState.store(STAGE_Race_Lobby_Start, std::memory_order_release);
					client.sendContext(summary, false);
					bSuccess = true;
					resp = "Selected community map #" + std::to_string(requestedIndex) + ": " + selRes.MapName +
						(!selRes.CreatorName.empty() ? (" by " + selRes.CreatorName) : "") + "!";
				}
				else
				{
					resp = selRes.ErrorMessage.empty() ? "Could not select that community map." : selRes.ErrorMessage;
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
					state.bIsLoadingScreen.store(true, std::memory_order_release);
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
				if (!IsRaceJoinable() || !raceJoinActionsRegistered)
				{
					resp = "The race is still loading, please wait a few seconds.";
					bSuccess = false;
				}
				else if (PressInGameButton("JoinButton"))
				{
					Logger::Printf("[Action]: STAGE 5: Neuro joined the game!\n");
					state.bIsLoadingScreen.store(false, std::memory_order_release);
					state.CurrentState.store(STAGE_Race_Game_Waiting, std::memory_order_release);
					telemetry.ResetLiveRace();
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
				ConfigureProceduralSurvivalSoloGrace(true);
				if (PressInGameButton("StartButton"))
				{
					const auto now = std::chrono::steady_clock::now();
					state.CurrentState.store(STAGE_Race_Game_Started, std::memory_order_release);
					telemetry.ResetLiveRace();
					desiredRaceCameraDistance = kDefaultRaceCameraDistance;
					bCustomCameraDistanceActive = false;
					bCinematicCameraActive = false;
					nextCinematicCameraRetryTime = {};
					ResetCinematicCameraState();
					raceCommentaryReadyTime = now + std::chrono::seconds(10);
					raceStartActionsReadyTime = now + std::chrono::seconds(11);
					telemetry.nextTelemetrySampleTime = raceCommentaryReadyTime;
					raceStartedActionsRegistered = false;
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
			std::string finishReason;
			if ((raceStartedActionsRegistered || IsRaceWinnerWidgetVisible() || IsRaceResultsWidgetVisible()) &&
				IsRaceActuallyFinished(&finishReason))
			{
				Logger::Printf("[STAGE 6->7] Race finish detected during action (%s).\n", finishReason.c_str());
				if (bCinematicCameraActive)
				{
					bCinematicCameraActive = false;
					SetCinematicCameraEnabled(false);
				}
				state.CurrentState.store(STAGE_Race_Game_Finished, std::memory_order_release);
				raceFinishStep = 0;
				resp = "The race has already finished!";
				break;
			}

			auto formatRaceStartWaitMsg = [](const char* actionDesc) -> std::string
			{
				const auto now = std::chrono::steady_clock::now();
				if (now < raceStartActionsReadyTime)
				{
					long long remainingSec = std::chrono::duration_cast<std::chrono::seconds>(
						raceStartActionsReadyTime - now + std::chrono::milliseconds(999)).count();
					if (remainingSec < 1)
						remainingSec = 1;
					return "The race is still starting! Wait " + std::to_string(remainingSec) +
						" more second(s) until the countdown finishes before " + actionDesc + ".";
				}
				return std::string("The race is still starting! Wait until the countdown finishes before ") + actionDesc + ".";
			};

			if (action.ActionName == "race_focus_first_place" ||
				action.ActionName == "race_focus_second_place" ||
				action.ActionName == "race_focus_third_place")
			{
				if (!raceStartedActionsRegistered)
				{
					resp = formatRaceStartWaitMsg("focusing players");
					break;
				}

				char focusKey = '1';
				int focusPosition = 1;
				if (action.ActionName == "race_focus_second_place")
				{
					focusKey = '2';
					focusPosition = 2;
				}
				else if (action.ActionName == "race_focus_third_place")
				{
					focusKey = '3';
					focusPosition = 3;
				}

				std::string focusSummary;
				if (FocusMarbleAtPositionSmooth(focusPosition, 0.85f, &focusSummary))
				{
					if (bCustomCameraDistanceActive)
					{
						SetFocusCameraDistance(desiredRaceCameraDistance);
					}
					bSuccess = true;
					resp = focusSummary.empty() ? GetPositionFocusSummary(focusPosition) : focusSummary;
				}
				else if (!focusSummary.empty())
				{
					// Blocked by minimum player-switch delay (do NOT fall back to PressKey).
					bSuccess = false;
					resp = focusSummary;
				}
				else
				{
					PressKey(focusKey);
					if (bCustomCameraDistanceActive)
					{
						SetFocusCameraDistance(desiredRaceCameraDistance);
					}
					bSuccess = true;
					resp = GetPositionFocusSummary(focusPosition);
				}
			}
			else if (action.ActionName == "race_focus_random_player")
			{
				if (!raceStartedActionsRegistered)
				{
					resp = formatRaceStartWaitMsg("focusing a random player");
					break;
				}

				std::string summary;
				if (FocusRandomMarbleSmooth(0.85f, &summary))
				{
					if (bCustomCameraDistanceActive)
					{
						SetFocusCameraDistance(desiredRaceCameraDistance);
					}
					bSuccess = true;
					resp = summary.empty() ? "Focused a random active player." : summary;
					Logger::Printf("[Action]: %s\n", resp.c_str());
				}
				else
				{
					resp = summary.empty() ? "Could not find any active players to focus right now." : summary;
					Logger::Printf("[Action]: race_focus_random_player failed: %s\n", resp.c_str());
				}
			}
			else if (action.ActionName == "race_focus_player")
			{
				if (!raceStartedActionsRegistered)
				{
					resp = formatRaceStartWaitMsg("focusing a player");
					break;
				}

				try
				{
					nlohmann::json parsedData = nlohmann::json::parse(action.RawData);
					if (parsedData.is_string())
					{
						parsedData = nlohmann::json::parse(parsedData.get<std::string>());
					}

					if (!parsedData.is_object() || !parsedData.contains("username") || !parsedData["username"].is_string())
					{
						resp = "The data format is incorrect. Please provide a string 'username'.";
						break;
					}

					const std::string requestedUsername = parsedData["username"].get<std::string>();
					std::string summary;
					if (FocusMarbleByNameSmooth(requestedUsername, 0.85f, &summary))
					{
						if (bCustomCameraDistanceActive)
						{
							SetFocusCameraDistance(desiredRaceCameraDistance);
						}
						bSuccess = true;
						resp = summary.empty() ? ("Now focusing " + requestedUsername + ".") : summary;
						Logger::Printf("[Action]: %s\n", resp.c_str());
					}
					else
					{
						resp = summary.empty()
							? ("Could not find an active player named '" + requestedUsername + "' in the race.")
							: summary;
						Logger::Printf("[Action]: race_focus_player('%s') failed: %s\n",
							requestedUsername.c_str(), resp.c_str());
					}
				}
				catch (const std::exception& e)
				{
					Logger::Printf("[DEBUG] JSON Parse Error in race_focus_player execution: %s\n", e.what());
					resp = "Failed to parse race_focus_player arguments.";
				}
			}
			else if (action.ActionName == "set_camera_distance")
			{
				if (!raceStartedActionsRegistered)
				{
					if (action.HasNeuroResponse)
						ClearCooldown("camera_distance_cooldown");
					resp = formatRaceStartWaitMsg("changing the camera distance");
					break;
				}

				try
				{
					nlohmann::json parsedData = nlohmann::json::parse(action.RawData);
					if (parsedData.is_string())
					{
						parsedData = nlohmann::json::parse(parsedData.get<std::string>());
					}

					if (!parsedData.is_object() || !parsedData.contains("distance") || !parsedData["distance"].is_number())
					{
						if (action.HasNeuroResponse)
							ClearCooldown("camera_distance_cooldown");
						resp = "The data format is incorrect. Please provide numeric 'distance'.";
						break;
					}

					const double requestedDistance = parsedData["distance"].get<double>();
					if (!std::isfinite(requestedDistance) ||
						requestedDistance < static_cast<double>(kMinRaceCameraDistance) ||
						requestedDistance > static_cast<double>(kMaxRaceCameraDistance))
					{
						if (action.HasNeuroResponse)
							ClearCooldown("camera_distance_cooldown");
						resp = "Camera distance must be between 150 and 6000.";
						break;
					}

					const float clampedDistance = static_cast<float>(requestedDistance);
					desiredRaceCameraDistance = clampedDistance;
					bCustomCameraDistanceActive = true;

					std::string focusedMarbleName;
					const bool bApplied = SetFocusCameraDistance(desiredRaceCameraDistance, &focusedMarbleName);
					if (bApplied)
					{

						char distBuf[32];
						const double rounded = std::round(requestedDistance);
						if (std::fabs(requestedDistance - rounded) < 0.05)
							snprintf(distBuf, sizeof(distBuf), "%.0f", rounded);
						else
							snprintf(distBuf, sizeof(distBuf), "%.1f", requestedDistance);

						if (focusedMarbleName.empty())
						{
							focusedMarbleName = GetSpectatedPlayerName();
						}

						bSuccess = true;
						if (!focusedMarbleName.empty())
						{
							resp = std::string("Set camera distance to ") + distBuf + " on " + focusedMarbleName + "'s marble.";
						}
						else
						{
							resp = std::string("Set camera distance to ") + distBuf +
								" (free camera updated; will also apply when focusing a marble).";
						}
						Logger::Printf("[Action]: Set camera distance to %s (target=%s)\n",
							distBuf, focusedMarbleName.empty() ? "<free/auto>" : focusedMarbleName.c_str());
					}
					else
					{
						if (action.HasNeuroResponse)
							ClearCooldown("camera_distance_cooldown");
						resp = "Could not find an active camera to adjust.";
					}
				}
				catch (const std::exception& e)
				{
					if (action.HasNeuroResponse)
						ClearCooldown("camera_distance_cooldown");
					Logger::Printf("[DEBUG] JSON Parse Error in set_camera_distance execution: %s\n", e.what());
					resp = "Failed to parse set_camera_distance arguments.";
				}
			}
			else if (action.ActionName == "set_global_gravity")
			{
				if (!raceStartedActionsRegistered)
				{
					if (action.HasNeuroResponse)
						ClearCooldown("gravity_cooldown");
					resp = formatRaceStartWaitMsg("changing global gravity");
					break;
				}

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
				if (!raceStartedActionsRegistered)
				{
					if (action.HasNeuroResponse)
						ClearCooldown("mass_cooldown");
					resp = formatRaceStartWaitMsg("changing marble mass");
					break;
				}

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
				if (!raceStartedActionsRegistered)
				{
					if (action.HasNeuroResponse)
						ClearCooldown("size_cooldown");
					resp = formatRaceStartWaitMsg("changing marble size");
					break;
				}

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
			if (pendingExitToMenu)
			{
				resp = "Already returning to the race menu, please wait...";
				break;
			}
			if (action.ActionName == "result_exit_race_menu")
			{
				if (ClickReturnToRaceMenu())
				{
					ResetCachedRacePointers();
					state.ActiveMassModifiers.clear();
					state.ActiveSizeModifiers.clear();
					state.IsGravityModified = false;

					const auto now = std::chrono::steady_clock::now();
					pendingExitToMenu = true;
					pendingExitAction = action;
					pendingExitMinWaitTime = now + kPostLoadActionDelay;
					pendingExitNextPollTime = now + std::chrono::milliseconds(500);
					pendingExitDetectedMenuTime = {};
					pendingExitDeadline = now + std::chrono::seconds(30);
					state.bIsLoadingScreen.store(true, std::memory_order_release);

					if (!pendingExitResultsUnregistered)
					{
						RegisterAnAction(EActionRegistry::Unregister, STAGE_Race_Game_At_Results, STAGE_Race_Game_At_Results, client);
						pendingExitResultsUnregistered = true;
					}

					Logger::Printf("[STAGE 8] Exit to race menu triggered; waiting for menu and 5s loading delay...\n");
					return;
				}
				else
				{
					resp = "Could not find the main menu button or it is not ready yet.";
				}
			}
			else if (action.ActionName == "result_next_random_map")
			{
				if (ClickNextRandomTrack())
				{
					ResetRaceSessionState(state, false);
					state.bIsLoadingScreen.store(true, std::memory_order_release);
					state.CurrentState.store(STAGE_Race_Game_Joining, std::memory_order_release);
					bSuccess = true;
					resp = "Starting the next race...";
				}
				else
				{
					resp = "Next random track is not available for this mode or the button is not ready.";
				}
			}
			break;
		}

		if (action.HasNeuroResponse)
		{
			client.sendActionResultById(action.ResponseId, bSuccess, resp);
		}
	}
}
