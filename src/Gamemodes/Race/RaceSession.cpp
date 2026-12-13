#include "Gamemodes/Race/RaceStateInternal.h"
#include <cctype>
#include <cmath>

namespace Mode_Race
{
	namespace Session
	{
	int joinedPlayers = 0;
	bool lobbyFull = false;
	bool joinableSent = false;
	int maxLobbySize = -1;
	bool bIsWaitingForResults = false;

	RaceTelemetryState telemetry;

	std::chrono::steady_clock::time_point raceCommentaryReadyTime{};
	std::chrono::steady_clock::time_point raceStartActionsReadyTime{};
	bool raceStartedActionsRegistered = false;
	bool communitySearchActionsRegistered = false;
	bool communitySelectIndexActionRegistered = false;
	bool hasPerformedCommunitySearch = false;
	int raceFinishStep = 0;
	std::chrono::steady_clock::time_point raceFinishStepTime{};
	std::chrono::steady_clock::time_point raceFinishDeadline{};

	EPendingMapOp pendingMapOp = EPendingMapOp::None;
	Mode_Menu::ERaceMapCategory pendingMapCategory = Mode_Menu::ERaceMapCategory::Standard;
	PendingAction pendingMapAction{};
	std::chrono::steady_clock::time_point pendingMapMinWaitTime{};
	std::chrono::steady_clock::time_point pendingMapDeadline{};
	bool pendingSearchSawLoading = false;
	bool pendingSearchWasReset = false;
	std::string pendingSearchQuery;

	bool pendingExitToMenu = false;
	bool pendingExitResultsUnregistered = false;
	PendingAction pendingExitAction{};
	std::chrono::steady_clock::time_point pendingExitMinWaitTime{};
	std::chrono::steady_clock::time_point pendingExitNextPollTime{};
	std::chrono::steady_clock::time_point pendingExitDetectedMenuTime{};
	std::chrono::steady_clock::time_point pendingExitDeadline{};
	bool raceJoinActionsRegistered = false;

	float desiredRaceCameraDistance = kDefaultRaceCameraDistance;
	bool bCustomCameraDistanceActive = false;
	bool bCinematicCameraActive = false;
	std::chrono::steady_clock::time_point nextCinematicCameraRetryTime{};
	}

	using namespace Session;

	bool IsExitToMenuPending()
	{
		return pendingExitToMenu;
	}

	bool AreRaceJoinActionsReady()
	{
		return raceJoinActionsRegistered;
	}

	void SetRaceJoinActionsRegistered(bool bRegistered)
	{
		raceJoinActionsRegistered = bRegistered;
	}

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
	NeuroIXWebsocket::Action actRaceFocusRandom("race_focus_random_player", "Focus a random active player in view", empty_schema);
	NeuroIXWebsocket::Action actResultMainMenu("result_exit_race_menu", "Exit to main menu after seeing the results.", empty_schema);
	NeuroIXWebsocket::Action actResultNextRandomMap("result_next_random_map", "Start the next map, randomly", empty_schema);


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
		pendingExitResultsUnregistered = false;
		pendingExitAction = {};
		pendingExitMinWaitTime = {};
		pendingExitNextPollTime = {};
		pendingExitDetectedMenuTime = {};
		pendingExitDeadline = {};

		if (stale.HasNeuroResponse)
		{
			client.sendActionResultById(stale.ResponseId, false, reason);
		}
	}


	namespace Session
	{
	void SyncCommunitySelectIndexAction(NeuroMarbles& client, size_t totalCount)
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

	void SyncCommunityActionsForCategory(NeuroMarbles& client, Mode_Menu::ERaceMapCategory category)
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

	std::string FormatSelectedMapSummary(Mode_Menu::ERaceMapCategory category, const Mode_Menu::RandomizeMapResult& res)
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

	bool FinishRandomizeNow(NeuroMarbles& client, MarblesGameState& state, Mode_Menu::ERaceMapCategory category, const PendingAction& action, std::string& outResp)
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

	std::string FormatCommunityMapListMessage(
		const std::vector<Mode_Menu::CommunityMapInfo>& maps,
		size_t totalCount,
		bool bIsSearchResult,
		bool bWasReset,
		const std::string& filterQuery)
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

	bool FinishSwitchCategoryNow(NeuroMarbles& client, Mode_Menu::ERaceMapCategory category, bool bAlreadySelected, std::string& outResp)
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

	bool FinishCommunitySearchNow(NeuroMarbles& client, std::string& outResp, bool bWasReset, const std::string& query)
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

	void ResetRaceSessionState(MarblesGameState& state, bool bResetMaxLobbySize)
	{
		joinedPlayers = 0;
		lobbyFull = false;
		joinableSent = false;
		if (bResetMaxLobbySize)
			maxLobbySize = -1;
		bIsWaitingForResults = false;
		telemetry.ResetAll();
		raceCommentaryReadyTime = {};
		raceStartActionsReadyTime = {};
		raceStartedActionsRegistered = false;
		raceJoinActionsRegistered = false;
		communitySearchActionsRegistered = false;
		communitySelectIndexActionRegistered = false;
		hasPerformedCommunitySearch = false;
		raceFinishStep = 0;
		raceFinishStepTime = {};
		raceFinishDeadline = {};
		pendingMapOp = EPendingMapOp::None;
		pendingMapAction = {};
		pendingMapMinWaitTime = {};
		pendingMapDeadline = {};
		pendingSearchSawLoading = false;
		pendingSearchWasReset = false;
		pendingSearchQuery.clear();
		Mode_Menu::ClearCommunityMapFilter();
		pendingExitToMenu = false;
		pendingExitResultsUnregistered = false;
		pendingExitAction = {};
		pendingExitMinWaitTime = {};
		pendingExitNextPollTime = {};
		pendingExitDetectedMenuTime = {};
		pendingExitDeadline = {};
		state.bIsLoadingScreen.store(false, std::memory_order_release);
		desiredRaceCameraDistance = kDefaultRaceCameraDistance;
		bCustomCameraDistanceActive = false;
		bCinematicCameraActive = false;
		nextCinematicCameraRetryTime = {};
		state.ActiveMassModifiers.clear();
		state.ActiveSizeModifiers.clear();
		state.IsGravityModified = false;
		ResetCachedRacePointers();
	}

	bool TelemetryEqualsIgnoreCase(const std::string& a, const std::string& b)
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

	bool EmitRaceContext(
		NeuroMarbles& client,
		const std::string& msg,
		bool bSilent,
		bool bBypassSpacing,
		std::chrono::steady_clock::time_point now)
	{
		if (msg.empty())
			return false;

		if (!bBypassSpacing &&
			telemetry.lastContextSentTime != std::chrono::steady_clock::time_point{} &&
			(now - telemetry.lastContextSentTime) < std::chrono::milliseconds(4500))
		{
			return false;
		}

		bool actualSilent = bSilent;
		if (!actualSilent &&
			!bBypassSpacing &&
			telemetry.lastLoudContextTime != std::chrono::steady_clock::time_point{} &&
			(now - telemetry.lastLoudContextTime) < std::chrono::seconds(10))
		{
			actualSilent = true;
		}

		client.sendContext(msg, actualSilent);
		telemetry.lastContextSentTime = now;
		if (!actualSilent)
		{
			telemetry.lastLoudContextTime = now;
		}

		Logger::Printf("[Neuro Context] (silent=%d) %s\n", actualSilent ? 1 : 0, msg.c_str());
		return true;
	}

	std::string FormatRacerCompact(const LiveRacerInfo& racer, bool bIsLapsMode, int requiredLaps)
	{
		std::string s = "#" + std::to_string(racer.Rank) + " " + racer.Name;
		std::vector<std::string> tags;

		if (racer.bIsLapsMarble && racer.Lap > 0)
		{
			if (requiredLaps > 0)
				tags.push_back("Lap " + std::to_string(racer.Lap) + "/" + std::to_string(requiredLaps));
			else
				tags.push_back("Lap " + std::to_string(racer.Lap));
		}
		else if (racer.Rank == 1 && !bIsLapsMode && racer.DistanceToFinishMeters >= 0.0f)
		{
			char buf[32];
			snprintf(buf, sizeof(buf), "%.0fm left", racer.DistanceToFinishMeters);
			tags.push_back(buf);
		}

		if (racer.Rank > 1 && racer.DistanceToAheadMeters >= 0.0f)
		{
			char buf[32];
			snprintf(buf, sizeof(buf), "+%.1fm", racer.DistanceToAheadMeters);
			tags.push_back(buf);
		}
		else if (racer.Rank == 1 && racer.SpeedMetersPerSec >= 0.0f)
		{
			char buf[32];
			snprintf(buf, sizeof(buf), "%.1f m/s", racer.SpeedMetersPerSec);
			tags.push_back(buf);
		}
		else if (tags.empty() && !racer.StatText.empty())
		{
			tags.push_back(racer.StatText);
		}

		if (!tags.empty())
		{
			s += " (";
			for (size_t i = 0; i < tags.size(); ++i)
			{
				if (i > 0) s += ", ";
				s += tags[i];
			}
			s += ")";
		}
		return s;
	}

	std::string BuildRaceOpeningBriefing(const LiveRaceSnapshot& snap)
	{
		std::string msg = "The race is underway";
		if (snap.bValid && !snap.MapName.empty())
		{
			msg += " on " + snap.MapName;
		}
		msg += "!";

		if (snap.bValid)
		{
			std::vector<std::string> meta;
			if (snap.bIsSurvivalMode)
			{
				meta.push_back("Procedural Survival");
			}
			else if (snap.bIsLapsMode)
			{
				if (snap.RequiredLaps > 0)
					meta.push_back("Laps mode (" + std::to_string(snap.RequiredLaps) + " laps)");
				else
					meta.push_back("Laps mode");
			}
			else if (snap.bIsCommunityMap)
			{
				meta.push_back("Community map");
			}
			else
			{
				meta.push_back("Standard Race");
			}

			if (snap.bWeightModeEnabled)
				meta.push_back("Weight mode active");
			if (snap.TotalPlayers > 0)
				meta.push_back(std::to_string(snap.TotalPlayers) + " marbles racing");
			if (!snap.TrackRecordSummary.empty())
				meta.push_back(snap.TrackRecordSummary);
			if (snap.bSelfInRace)
				meta.push_back("Your marble is in the race");

			if (!meta.empty())
			{
				msg += " [";
				for (size_t i = 0; i < meta.size(); ++i)
				{
					if (i > 0) msg += " | ";
					msg += meta[i];
				}
				msg += "]";
			}
		}

		msg += " Focus actions (race_focus_first_place, race_focus_second_place, race_focus_third_place), camera distance control (set_camera_distance), and race modifiers (set_global_gravity, set_marble_mass, set_marble_size) are now unlocked.";
		return msg;
	}

	std::string BuildLiveRaceDigest(
		const LiveRaceSnapshot& snap,
		const std::string& newStory,
		const std::vector<std::string>& newFeedItems,
		std::string& outSignature)
	{
		std::string sig = std::to_string(snap.AliveCount) + "/" +
			std::to_string(snap.FinishedCount) + "/" +
			std::to_string(snap.EliminatedCount) + "|" +
			std::to_string(snap.SurvivalPiecesSurvived) + "|" +
			snap.EndTimerText + "|" +
			std::to_string(snap.SelfRank) + "|" +
			newStory;

		std::string msg = "Race update";
		if (snap.ElapsedSeconds >= 1.0f)
		{
			const int totalSec = static_cast<int>(snap.ElapsedSeconds);
			const int mins = totalSec / 60;
			const int secs = totalSec % 60;
			char timeBuf[32];
			if (mins > 0)
				snprintf(timeBuf, sizeof(timeBuf), " (%dm %02ds)", mins, secs);
			else
				snprintf(timeBuf, sizeof(timeBuf), " (%ds)", secs);
			msg += timeBuf;
		}
		msg += ": ";

		if (!snap.TopRacers.empty())
		{
			const size_t showCount = (snap.TopRacers.size() < 4) ? snap.TopRacers.size() : 4;
			msg += "Top " + std::to_string(showCount) + ": ";
			for (size_t i = 0; i < showCount; ++i)
			{
				if (i > 0) msg += ", ";
				msg += FormatRacerCompact(snap.TopRacers[i], snap.bIsLapsMode, snap.RequiredLaps);
				sig += "|" + snap.TopRacers[i].Name;
			}
			msg += ". ";
		}

		msg += "Field: " + std::to_string(snap.AliveCount) + " racing, " +
			std::to_string(snap.FinishedCount) + " finished, " +
			std::to_string(snap.EliminatedCount) + " eliminated.";

		if (snap.bIsSurvivalMode)
		{
			msg += " Pieces survived: " + std::to_string(snap.SurvivalPiecesSurvived) + ".";
		}

		if (snap.bEndTimerActive && !snap.EndTimerText.empty())
		{
			msg += " End timer: " + snap.EndTimerText + ".";
		}

		if (snap.bSelfInRace)
		{
			if (snap.bSelfAlive)
			{
				if (snap.SelfRank > 0)
				{
					msg += " You are currently #" + std::to_string(snap.SelfRank);
					if (snap.SelfSpeedMetersPerSec >= 0.0f)
					{
						char sBuf[32];
						snprintf(sBuf, sizeof(sBuf), " (%.1f m/s)", snap.SelfSpeedMetersPerSec);
						msg += sBuf;
					}
					msg += ".";
				}
				else
				{
					msg += " Your marble is still rolling.";
				}
			}
			else if (snap.SelfRank > 0 && snap.SelfRank <= snap.FinishedCount)
			{
				msg += " You already finished (#" + std::to_string(snap.SelfRank) + ").";
			}
			else
			{
				msg += " Your marble is out of the race.";
			}
		}

		if (!snap.SpectatingName.empty())
		{
			msg += " Camera: " + snap.SpectatingName;
			if (snap.SpectatingRank > 0)
			{
				msg += " (#" + std::to_string(snap.SpectatingRank) + ")";
			}
			msg += ".";
		}

		if (!newStory.empty())
		{
			msg += " Highlight: " + newStory + ".";
		}
		else if (!newFeedItems.empty())
		{
			msg += " Feed: " + newFeedItems.back() + ".";
			sig += "|" + newFeedItems.back();
		}

		outSignature = std::move(sig);
		return msg;
	}

	void ClearCooldown(const char* cooldownKey)
	{
		std::lock_guard<std::mutex> cdLock(GetGlobalCooldownsMutex());
		GetGlobalCooldowns().erase(cooldownKey);
	}
	}
}
