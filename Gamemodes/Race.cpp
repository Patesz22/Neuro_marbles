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
	static std::chrono::steady_clock::time_point raceStartActionsReadyTime{};
	static bool raceStartedActionsRegistered = false;
	static bool communitySearchActionsRegistered = false;
	static bool communitySelectIndexActionRegistered = false;
	static bool hasPerformedCommunitySearch = false;
	static int raceFinishStep = 0;
	static std::chrono::steady_clock::time_point raceFinishStepTime{};

	enum class EPendingMapOp
	{
		None,
		Randomize,
		SwitchCategory,
		CommunitySearch
	};

	static EPendingMapOp pendingMapOp = EPendingMapOp::None;
	static Mode_Menu::ERaceMapCategory pendingMapCategory = Mode_Menu::ERaceMapCategory::Standard;
	static PendingAction pendingMapAction{};
	static std::chrono::steady_clock::time_point pendingMapMinWaitTime{};
	static std::chrono::steady_clock::time_point pendingMapDeadline{};
	static bool pendingSearchSawLoading = false;
	static bool pendingSearchWasReset = false;
	static std::string pendingSearchQuery;

	static bool pendingExitToMenu = false;
	static PendingAction pendingExitAction{};
	static std::chrono::steady_clock::time_point pendingExitMinWaitTime{};
	static std::chrono::steady_clock::time_point pendingExitNextPollTime{};
	static std::chrono::steady_clock::time_point pendingExitDeadline{};
	static std::chrono::steady_clock::time_point pendingFocusCameraDistanceApplyUntil{};

	bool AreRaceStartedActionsReady()
	{
		return raceStartedActionsRegistered;
	}

	void SetRaceStartedActionsRegistered(bool bRegistered)
	{
		raceStartedActionsRegistered = bRegistered;
	}

	bool AreCommunitySearchActionsReady()
	{
		Mode_Menu::ERaceMapCategory currentCategory = Mode_Menu::ERaceMapCategory::Standard;
		return Mode_Menu::GetCurrentRaceMapCategory(currentCategory) &&
			currentCategory == Mode_Menu::ERaceMapCategory::Community;
	}

	void SetCommunitySearchActionsRegistered(bool bRegistered)
	{
		communitySearchActionsRegistered = bRegistered;
	}

	bool AreCommunitySelectIndexActionReady()
	{
		if (!AreCommunitySearchActionsReady() || !hasPerformedCommunitySearch)
			return false;

		const size_t count = Mode_Menu::GetFilteredCommunityMapCount();
		return count > 0 && count < 20;
	}

	void SetCommunitySelectIndexActionRegistered(bool bRegistered)
	{
		communitySelectIndexActionRegistered = bRegistered;
	}

	// Race-Specific Neuro Actions
	nlohmann::json empty_schema;
	NeuroIXWebsocket::Action actMenuGoBack("menu_go_back", "Go back to the gamemode selection menu screen.", empty_schema);

	NeuroIXWebsocket::Action actRaceRandomMap("randomize_race_map", "Randomize the race map from the currently selected track category!", empty_schema);
	NeuroIXWebsocket::Action actRaceStartLobby("race_start_lobby", "Start the lobby so players can join!", empty_schema);
	NeuroIXWebsocket::Action actRaceJoinGame("race_join_game", "Spawn your own marble into the race!", empty_schema);
	NeuroIXWebsocket::Action actRaceStartGame("race_start_game", "Start the race on the current map once chat has finished joining or the lobby is full.", empty_schema);

	NeuroIXWebsocket::Action actRaceFocusFirst("race_focus_first_place", "Focus the first place player in view", empty_schema);
	NeuroIXWebsocket::Action actRaceFocusSecond("race_focus_second_place", "Focus the second place player in view", empty_schema);
	NeuroIXWebsocket::Action actRaceFocusThird("race_focus_third_place", "Focus the third place player in view", empty_schema);
	NeuroIXWebsocket::Action actRotateCamera("rotate_cam", "Rotate the camera so chat can see better", empty_schema);
	NeuroIXWebsocket::Action actResultMainMenu("result_exit_race_menu", "Exit to main menu after seeing the results.", empty_schema);
	NeuroIXWebsocket::Action actResultNextRandomMap("result_next_random_map", "Start the next map, randomly", empty_schema);

	static void SyncCommunitySelectIndexAction(NeuroMarbles& client, size_t totalCount)
	{
		const bool bShouldRegister = AreCommunitySearchActionsReady() &&
			hasPerformedCommunitySearch &&
			totalCount > 0 &&
			totalCount < 20 &&
			actSelectCommunityMapIndex != nullptr;

		if (bShouldRegister)
		{
			if (!communitySelectIndexActionRegistered)
			{
				client.sendRegisterActions({ *actSelectCommunityMapIndex });
				communitySelectIndexActionRegistered = true;
				Logger::Printf("[STAGE 3] Registered select_community_map_index action (%zu result(s) < 20).\n", totalCount);
			}
		}
		else if (communitySelectIndexActionRegistered)
		{
			client.sendUnregisterActions({ "select_community_map_index" });
			communitySelectIndexActionRegistered = false;
			Logger::Printf("[STAGE 3] Unregistered select_community_map_index action (totalCount=%zu, searched=%d).\n",
				totalCount,
				hasPerformedCommunitySearch ? 1 : 0);
		}
	}

	static void SyncCommunityActionsForCategory(NeuroMarbles& client, Mode_Menu::ERaceMapCategory category)
	{
		if (category == Mode_Menu::ERaceMapCategory::Community)
		{
			if (!communitySearchActionsRegistered && actSearchCommunityMaps)
			{
				client.sendRegisterActions({ *actSearchCommunityMaps });
				communitySearchActionsRegistered = true;
				Logger::Printf("[STAGE 3] Registered search_community_maps action.\n");
			}
		}
		else
		{
			Mode_Menu::ClearCommunityMapFilter();
			hasPerformedCommunitySearch = false;
			std::vector<std::string> toUnregister;
			if (communitySearchActionsRegistered)
			{
				toUnregister.emplace_back("search_community_maps");
				communitySearchActionsRegistered = false;
			}
			if (communitySelectIndexActionRegistered)
			{
				toUnregister.emplace_back("select_community_map_index");
				communitySelectIndexActionRegistered = false;
			}
			if (!toUnregister.empty())
			{
				client.sendUnregisterActions(toUnregister);
				Logger::Printf("[STAGE 3] Unregistered community map actions.\n");
			}
		}
	}

	static std::string FormatSelectedMapSummary(Mode_Menu::ERaceMapCategory category, const Mode_Menu::RandomizeMapResult& res)
	{
		std::string summary = "Map selected (";
		summary.append(Mode_Menu::RaceMapCategoryToString(category));
		summary.append("): ");
		summary.append(res.MapName);
		if (!res.CreatorName.empty())
		{
			summary.append(" by ");
			summary.append(res.CreatorName);
		}
		return summary;
	}

	static bool FinishRandomizeNow(NeuroMarbles& client, MarblesGameState& state, Mode_Menu::ERaceMapCategory category, const PendingAction& action, std::string& outResp)
	{
		const Mode_Menu::RandomizeMapResult mapRes = Mode_Menu::RandomizeRaceMap(category);
		if (mapRes.bSuccess)
		{
			const std::string summary = FormatSelectedMapSummary(category, mapRes);
			Logger::Printf("[Action]: STAGE 3: %s\n", summary.c_str());
			state.CurrentState.store(STAGE_Race_Lobby_Start, std::memory_order_release);
			client.sendContext(summary, false);
			outResp = "Picked a random " + std::string(Mode_Menu::RaceMapCategoryToString(category)) + " map: " + mapRes.MapName +
				(!mapRes.CreatorName.empty() ? (" by " + mapRes.CreatorName) : "") + "!";
			return true;
		}

		outResp = mapRes.ErrorMessage.empty() ? "Could not randomize a map for that category." : mapRes.ErrorMessage;
		return false;
	}

	static std::string FormatCommunityMapListMessage(
		const std::vector<Mode_Menu::CommunityMapInfo>& maps,
		size_t totalCount,
		bool bIsSearchResult,
		bool bWasReset = false,
		const std::string& filterQuery = "")
	{
		if (maps.empty() || totalCount == 0)
		{
			if (bWasReset)
			{
				return "Reset the Community map search, but 0 maps are currently listed yet. Try waiting a moment or running search_community_maps again.";
			}
			return bIsSearchResult
				? "Community search finished, but 0 maps matched '" + filterQuery + "'. Try a different map name keyword or creator username, or pass an empty string \"\" to reset to Latest maps."
				: "Switched to the Community track category! No maps are currently listed yet; use search_community_maps to search or try randomize_race_map once maps load.";
		}

		std::string msg;
		if (!bIsSearchResult)
		{
			msg = "Switched to the Community track category! Showing " + std::to_string(maps.size()) + " of " + std::to_string(totalCount) + " listed map(s):\n";
		}
		else if (bWasReset)
		{
			msg = "Reset the Community map list to Latest! Showing " + std::to_string(maps.size()) + " of " + std::to_string(totalCount) + " map(s):\n";
		}
		else if (!filterQuery.empty())
		{
			msg = "Found " + std::to_string(totalCount) + " community map(s) matching '" + filterQuery + "'" +
				(totalCount > maps.size() ? (" (showing top " + std::to_string(maps.size()) + ")") : "") + ":\n";
		}
		else
		{
			msg = "Found " + std::to_string(totalCount) + " community map(s)" +
				(totalCount > maps.size() ? (" (showing top " + std::to_string(maps.size()) + ")") : "") + ":\n";
		}

		for (size_t i = 0; i < maps.size(); ++i)
		{
			msg += std::to_string(i + 1) + ". " + maps[i].MapName;
			if (!maps[i].CreatorName.empty())
			{
				msg += " (by " + maps[i].CreatorName + ")";
			}
			msg += "\n";
		}

		if (bIsSearchResult && totalCount > 0 && totalCount < 20)
		{
			msg += "Use select_community_map_index with 'index' (1-" + std::to_string(totalCount) +
				") to pick one, randomize_race_map to pick randomly from these results, or search_community_maps to search again.";
		}
		else
		{
			msg += "There are " + std::to_string(totalCount) + " maps listed; you should use randomize_race_map or search_community_maps to narrow below 20 results.";
		}
		return msg;
	}

	static bool FinishSwitchCategoryNow(NeuroMarbles& client, Mode_Menu::ERaceMapCategory category, bool bAlreadySelected, std::string& outResp)
	{
		hasPerformedCommunitySearch = false;
		SyncCommunityActionsForCategory(client, category);

		const std::string catName = Mode_Menu::RaceMapCategoryToString(category);
		Logger::Printf("[Action]: STAGE 3: Active race category is now '%s' (alreadySelected=%d).\n",
			catName.c_str(), bAlreadySelected ? 1 : 0);

		if (category == Mode_Menu::ERaceMapCategory::Community)
		{
			const size_t totalCount = Mode_Menu::GetFilteredCommunityMapCount();
			SyncCommunitySelectIndexAction(client, totalCount);
			const std::vector<Mode_Menu::CommunityMapInfo> maps = Mode_Menu::GetVisibleCommunityMaps(10);
			outResp = FormatCommunityMapListMessage(maps, totalCount, false);
		}
		else
		{
			outResp = (bAlreadySelected ? "Already on the " : "Switched to the ") + catName +
				" track category! Use randomize_race_map to pick a random track from this category, or switch_race_category to change tabs.";
		}
		return true;
	}

	static bool FinishCommunitySearchNow(NeuroMarbles& client, std::string& outResp, bool bWasReset, const std::string& query)
	{
		hasPerformedCommunitySearch = true;
		const size_t totalCount = Mode_Menu::GetFilteredCommunityMapCount();
		const std::vector<Mode_Menu::CommunityMapInfo> maps =
			Mode_Menu::GetVisibleCommunityMaps(totalCount < 20 ? 19 : 15);

		SyncCommunitySelectIndexAction(client, totalCount);

		Logger::Printf("[Action]: STAGE 3: Community search completed (reset=%d, query='%s') with %zu total matching map(s).\n",
			bWasReset ? 1 : 0,
			query.c_str(),
			totalCount);

		outResp = FormatCommunityMapListMessage(maps, totalCount, true, bWasReset, query);

		if (!maps.empty() && totalCount > 0)
		{
			std::string ctxMsg = "Community map names";
			if (!query.empty())
			{
				ctxMsg += " for '" + query + "'";
			}
			ctxMsg += " (" + std::to_string(totalCount) + " total):\n";
			for (size_t i = 0; i < maps.size(); ++i)
			{
				ctxMsg += std::to_string(i + 1) + ". " + maps[i].MapName;
				if (!maps[i].CreatorName.empty())
				{
					ctxMsg += " (by " + maps[i].CreatorName + ")";
				}
				ctxMsg += "\n";
			}
			if (totalCount < 20)
			{
				ctxMsg += "You can use select_community_map_index (1-" + std::to_string(totalCount) + ") to select a map.";
			}
			else
			{
				ctxMsg += "There are " + std::to_string(totalCount) + " results; you should use random, or search to narrow under 20.";
			}
			client.sendContext(ctxMsg, true);
		}

		return true;
	}

	void CancelPendingRandomize(NeuroMarbles& client, const std::string& reason)
	{
		if (pendingMapOp == EPendingMapOp::None)
			return;

		PendingAction stale = std::move(pendingMapAction);
		pendingMapOp = EPendingMapOp::None;
		pendingMapAction = {};
		pendingMapMinWaitTime = {};
		pendingMapDeadline = {};
		pendingSearchSawLoading = false;
		pendingSearchWasReset = false;
		pendingSearchQuery.clear();

		if (stale.HasNeuroResponse)
		{
			client.sendActionResultById(stale.ResponseId, false, reason);
		}
	}

	void CancelPendingExitToMenu(NeuroMarbles& client, const std::string& reason)
	{
		if (!pendingExitToMenu)
			return;

		PendingAction stale = std::move(pendingExitAction);
		pendingExitToMenu = false;
		pendingExitAction = {};
		pendingExitMinWaitTime = {};
		pendingExitNextPollTime = {};
		pendingExitDeadline = {};

		if (stale.HasNeuroResponse)
		{
			client.sendActionResultById(stale.ResponseId, false, reason);
		}
	}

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
		raceStartActionsReadyTime = {};
		raceStartedActionsRegistered = false;
		communitySearchActionsRegistered = false;
		communitySelectIndexActionRegistered = false;
		hasPerformedCommunitySearch = false;
		raceFinishStep = 0;
		raceFinishStepTime = {};
		pendingMapOp = EPendingMapOp::None;
		pendingMapAction = {};
		pendingMapMinWaitTime = {};
		pendingMapDeadline = {};
		pendingSearchSawLoading = false;
		pendingSearchWasReset = false;
		pendingSearchQuery.clear();
		Mode_Menu::ClearCommunityMapFilter();
		pendingExitToMenu = false;
		pendingExitAction = {};
		pendingExitMinWaitTime = {};
		pendingExitNextPollTime = {};
		pendingExitDeadline = {};
		pendingFocusCameraDistanceApplyUntil = {};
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
					raceStartActionsReadyTime = now + std::chrono::seconds(11);
					raceStartedActionsRegistered = false;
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
				const char* placeLabel = "first";
				if (action.ActionName == "race_focus_second_place")
				{
					focusKey = '2';
					placeLabel = "second";
				}
				else if (action.ActionName == "race_focus_third_place")
				{
					focusKey = '3';
					placeLabel = "third";
				}

				PressKey(focusKey);
				SetFocusCameraDistance(1500.0f);
				pendingFocusCameraDistanceApplyUntil = std::chrono::steady_clock::now() + std::chrono::milliseconds(250);

				std::string tmp = "Currently viewing ";
				tmp.append(GetSpectatedPlayerName());
				client.sendContext(tmp, false);
				bSuccess = true;
				resp = std::string("I am currently watching ") + placeLabel + " place. Let's cheer for them!";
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
					pendingExitMinWaitTime = now + std::chrono::milliseconds(500);
					pendingExitNextPollTime = pendingExitMinWaitTime;
					pendingExitDeadline = now + std::chrono::seconds(20);

					Logger::Printf("[STAGE 8] Exit to race menu triggered; waiting for menu to load...\n");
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

	void ProcessIdle(NeuroMarbles& client, MarblesGameState& state, int searchTick)
	{
		ENeuroState currentState = state.CurrentState.load(std::memory_order_acquire);

		if (pendingMapOp != EPendingMapOp::None)
		{
			if (currentState != STAGE_Race_Map_Select)
			{
				CancelPendingRandomize(client, "Cancelled map operation because the game state changed.");
			}
			else
			{
				const auto now = std::chrono::steady_clock::now();

				if (pendingMapOp == EPendingMapOp::Randomize)
				{
					const bool bReady = (now >= pendingMapMinWaitTime && Mode_Menu::AreRaceMapsReady(pendingMapCategory));
					const bool bFinishedEmpty = (now >= (pendingMapMinWaitTime + std::chrono::seconds(1)) &&
						!Mode_Menu::IsRaceCategoryLoading(pendingMapCategory));

					if (bReady || bFinishedEmpty)
					{
						const PendingAction completedAction = std::move(pendingMapAction);
						const Mode_Menu::ERaceMapCategory completedCategory = pendingMapCategory;
						pendingMapOp = EPendingMapOp::None;
						pendingMapAction = {};
						pendingMapMinWaitTime = {};
						pendingMapDeadline = {};
						pendingSearchSawLoading = false;

						std::string resp;
						const bool bOk = FinishRandomizeNow(client, state, completedCategory, completedAction, resp);
						if (completedAction.HasNeuroResponse)
						{
							client.sendActionResultById(completedAction.ResponseId, bOk, resp);
						}

						currentState = state.CurrentState.load(std::memory_order_acquire);
					}
					else if (now >= pendingMapDeadline)
					{
						const Mode_Menu::ERaceMapCategory timedOutCategory = pendingMapCategory;
						Logger::Printf("[STAGE 3] Timed out waiting for '%s' map list to load.\n",
							Mode_Menu::RaceMapCategoryToString(timedOutCategory));
						CancelPendingRandomize(client, std::string("Timed out waiting for ") +
							Mode_Menu::RaceMapCategoryToString(timedOutCategory) + " maps to load.");
					}
				}
				else if (pendingMapOp == EPendingMapOp::SwitchCategory)
				{
					const bool bLoading = Mode_Menu::IsRaceCategoryLoading(pendingMapCategory);
					if (bLoading)
					{
						pendingSearchSawLoading = true;
					}

					const bool bReady = !bLoading && (pendingSearchSawLoading || now >= pendingMapMinWaitTime);
					if (bReady)
					{
						const PendingAction completedAction = std::move(pendingMapAction);
						const Mode_Menu::ERaceMapCategory completedCategory = pendingMapCategory;
						pendingMapOp = EPendingMapOp::None;
						pendingMapAction = {};
						pendingMapMinWaitTime = {};
						pendingMapDeadline = {};
						pendingSearchSawLoading = false;

						std::string resp;
						const bool bOk = FinishSwitchCategoryNow(client, completedCategory, false, resp);
						if (completedAction.HasNeuroResponse)
						{
							client.sendActionResultById(completedAction.ResponseId, bOk, resp);
						}
					}
					else if (now >= pendingMapDeadline)
					{
						const Mode_Menu::ERaceMapCategory timedOutCategory = pendingMapCategory;
						Mode_Menu::ERaceMapCategory actualCategory = Mode_Menu::ERaceMapCategory::Standard;
						if (Mode_Menu::GetCurrentRaceMapCategory(actualCategory))
						{
							SyncCommunityActionsForCategory(client, actualCategory);
						}
						Logger::Printf("[STAGE 3] Timed out waiting for '%s' tab to finish loading.\n",
							Mode_Menu::RaceMapCategoryToString(timedOutCategory));
						CancelPendingRandomize(client, std::string("Timed out waiting for ") +
							Mode_Menu::RaceMapCategoryToString(timedOutCategory) + " tab to load.");
					}
				}
				else if (pendingMapOp == EPendingMapOp::CommunitySearch)
				{
					const bool bFetching = Mode_Menu::IsCommunityMapsFetching();
					if (bFetching)
					{
						pendingSearchSawLoading = true;
					}

					const bool bReady = !bFetching && (pendingSearchSawLoading || now >= pendingMapMinWaitTime);
					if (bReady)
					{
						const PendingAction completedAction = std::move(pendingMapAction);
						const bool bWasReset = pendingSearchWasReset;
						const std::string completedQuery = std::move(pendingSearchQuery);
						pendingMapOp = EPendingMapOp::None;
						pendingMapAction = {};
						pendingMapMinWaitTime = {};
						pendingMapDeadline = {};
						pendingSearchSawLoading = false;
						pendingSearchWasReset = false;
						pendingSearchQuery.clear();

						std::string resp;
						const bool bOk = FinishCommunitySearchNow(client, resp, bWasReset, completedQuery);
						if (completedAction.HasNeuroResponse)
						{
							client.sendActionResultById(completedAction.ResponseId, bOk, resp);
						}
					}
					else if (now >= pendingMapDeadline)
					{
						Logger::Printf("[STAGE 3] Timed out waiting for Community map search results.\n");
						CancelPendingRandomize(client, "Timed out waiting for Community map search results.");
					}
				}
			}
		}
		else if (currentState == STAGE_Race_Map_Select && lastState == STAGE_Race_Map_Select && (searchTick % 25 == 0))
		{
			Mode_Menu::ERaceMapCategory activeCategory = Mode_Menu::ERaceMapCategory::Standard;
			if (Mode_Menu::GetCurrentRaceMapCategory(activeCategory))
			{
				SyncCommunityActionsForCategory(client, activeCategory);
				if (activeCategory == Mode_Menu::ERaceMapCategory::Community)
				{
					if (Mode_Menu::SyncCommunityManualUiReset())
					{
						hasPerformedCommunitySearch = false;
						SyncCommunitySelectIndexAction(client, Mode_Menu::GetFilteredCommunityMapCount());
					}
				}
			}
		}

		bool bSendCompletedExitResult = false;
		bool bCompletedExitSuccess = false;
		PendingAction completedExitAction{};
		std::string completedExitResp;

		if (pendingExitToMenu)
		{
			if (currentState != STAGE_Race_Game_At_Results)
			{
				CancelPendingExitToMenu(client, "Cancelled returning to menu because the game state changed.");
			}
			else
			{
				const auto now = std::chrono::steady_clock::now();
				if (now >= pendingExitMinWaitTime && now >= pendingExitNextPollTime)
				{
					pendingExitNextPollTime = now + std::chrono::milliseconds(150);

					if (Mode_Menu::IsRaceMapSelectionActive())
					{
						completedExitAction = std::move(pendingExitAction);
						ResetRaceSessionState(state, true);
						state.CurrentState.store(STAGE_Race_Map_Select, std::memory_order_release);
						currentState = STAGE_Race_Map_Select;
						bSendCompletedExitResult = true;
						bCompletedExitSuccess = true;
						completedExitResp = "I have returned to the race track selection menu.";
						Logger::Printf("[STAGE 8] Race map selection widget detected; transitioning to STAGE_Race_Map_Select.\n");
					}
					else if (Mode_Menu::IsExperienceSelectorActive())
					{
						completedExitAction = std::move(pendingExitAction);
						ResetRaceSessionState(state, true);
						state.CurrentState.store(STAGE_Gamemode_Select, std::memory_order_release);
						RegisterAnAction(EActionRegistry::Unregister, lastState, STAGE_Gamemode_Select, client);
						RegisterAnAction(EActionRegistry::Register, lastState, STAGE_Gamemode_Select, client);
						client.sendContext("We are at the game mode selection screen. Please select the gamemode for chat to play!", true);
						lastState = STAGE_Gamemode_Select;
						if (completedExitAction.HasNeuroResponse)
						{
							client.sendActionResultById(completedExitAction.ResponseId, true, "I have returned to the gamemode selection menu.");
						}
						Logger::Printf("[STAGE 8] Experience selector detected; transitioning to STAGE_Gamemode_Select.\n");
						return;
					}
					else if (now >= pendingExitDeadline)
					{
						if (Mode_Menu::IsMainMenuWorldActive())
						{
							completedExitAction = std::move(pendingExitAction);
							ResetRaceSessionState(state, true);
							state.CurrentState.store(STAGE_Race_Map_Select, std::memory_order_release);
							currentState = STAGE_Race_Map_Select;
							bSendCompletedExitResult = true;
							bCompletedExitSuccess = true;
							completedExitResp = "Returned to the main menu world.";
							Logger::Printf("[STAGE 8] Main menu world active at exit deadline; transitioning to STAGE_Race_Map_Select.\n");
						}
						else
						{
							Logger::Printf("[STAGE 8] Timed out waiting for race menu to load after clicking Return to Race Menu.\n");
							CancelPendingExitToMenu(client, "Timed out waiting to return to the race menu.");
						}
					}
				}
			}
		}

		if ((currentState == STAGE_Race_Game_Joining) && IsRaceJoinable() && !joinableSent)
		{
			client.sendContext("The race has loaded, the lobby is joinable!" + GetRaceModeJoinInfo(), false);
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
			{
				Mode_Menu::ERaceMapCategory activeCategory = Mode_Menu::ERaceMapCategory::Standard;
				Mode_Menu::GetCurrentRaceMapCategory(activeCategory);
				std::string msg = std::string("We need to pick a track to race on! Currently selected category: ") +
					Mode_Menu::RaceMapCategoryToString(activeCategory) +
					". Use randomize_race_map to pick a random track in the current category, switch_race_category ('standard', 'laps', or 'community') to switch track tabs, or menu_go_back to return to mode selection.";
				if (activeCategory == Mode_Menu::ERaceMapCategory::Community)
				{
					msg += " In Community mode, you can also use search_community_maps (and select_community_map_index once search results are narrowed below 20).";
				}
				client.sendContext(msg, true);
				break;
			}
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

		if (bSendCompletedExitResult && completedExitAction.HasNeuroResponse)
		{
			client.sendActionResultById(completedExitAction.ResponseId, bCompletedExitSuccess, completedExitResp);
		}


		switch (currentState)
		{
		case STAGE_Race_Game_Started:
		{
			const auto now = std::chrono::steady_clock::now();
			if (pendingFocusCameraDistanceApplyUntil != std::chrono::steady_clock::time_point{})
			{
				SetFocusCameraDistance(1500.0f);
				if (now >= pendingFocusCameraDistanceApplyUntil)
				{
					pendingFocusCameraDistanceApplyUntil = {};
				}
			}

			if (now < raceCommentaryReadyTime)
			{
				break;
			}

			if (!raceStartedActionsRegistered && now >= raceStartActionsReadyTime)
			{
				std::vector<NeuroIXWebsocket::Action> actionsToRegister = {
					actRaceFocusFirst,
					actRaceFocusSecond,
					actRaceFocusThird
				};
				if (actSetGlobalGravity) actionsToRegister.push_back(*actSetGlobalGravity);
				if (actSetMarbleMass) actionsToRegister.push_back(*actSetMarbleMass);
				if (actSetMarbleSize) actionsToRegister.push_back(*actSetMarbleSize);

				client.sendRegisterActions(actionsToRegister);
				client.sendContext("The race has started! You can now use the focus player actions (race_focus_first_place, race_focus_second_place, race_focus_third_place) and race modifier actions (set_global_gravity, set_marble_mass, set_marble_size).", true);
				raceStartedActionsRegistered = true;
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
			if (!pendingExitToMenu)
			{
				AutoScrollRaceResults(searchTick);
			}
			break;
		}
	}


}
