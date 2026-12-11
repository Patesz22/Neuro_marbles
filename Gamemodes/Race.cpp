#pragma once
#include "GameModes.h"
#include "main.h"
#include "Menu.h"
#include "Race.h"
#include "misc.h"
#include <cctype>
#include <cmath>

extern ENeuroState lastState;

namespace Mode_Race
{

	static int joinedPlayers = 0;
	static bool lobbyFull = false;
	static bool joinableSent = false;
	static int maxLobbySize = -1;
	static bool bIsWaitingForResults = false;

	struct RaceTelemetryState
	{
		// Lobby batching
		std::chrono::steady_clock::time_point lastJoinReportTime{};
		int lastReportedJoinedPlayers = 0;

		// Live race sampling & anti-flood cooldowns
		std::chrono::steady_clock::time_point nextTelemetrySampleTime{};
		std::chrono::steady_clock::time_point lastContextSentTime{};
		std::chrono::steady_clock::time_point lastLoudContextTime{};
		std::chrono::steady_clock::time_point lastDigestSentTime{};
		std::chrono::steady_clock::time_point lastLeadChangeTime{};
		std::chrono::steady_clock::time_point lastBattleContextTime{};
		std::chrono::steady_clock::time_point lastSelfContextTime{};

		// Leader tracking with 3-sample hysteresis
		std::string observedLeader;
		std::string previousLeader;
		int consecutiveLeaderSamples = 0;
		std::string lastAnnouncedLeader;

		// Rolling 2.5s elimination burst window
		std::chrono::steady_clock::time_point elimBurstWindowStart{};
		int elimBurstCount = 0;
		int lastSampleEliminatedCount = 0;

		// One-shot & edge trackers
		bool sentFinished1st = false;
		bool sentNearFinishAlert = false;
		bool wasEndTimerActive = false;
		bool wasSelfInRace = false;
		bool wasSelfAlive = false;
		bool selfFinishedOrElimReported = false;
		int lastSelfRank = 0;
		std::string lastDigestSignature;
		std::string lastAutoCamStory;
		std::vector<std::string> seenFeedEntries;

		void ResetLiveRace()
		{
			nextTelemetrySampleTime = {};
			lastContextSentTime = {};
			lastLoudContextTime = {};
			lastDigestSentTime = {};
			lastLeadChangeTime = {};
			lastBattleContextTime = {};
			lastSelfContextTime = {};
			observedLeader.clear();
			previousLeader.clear();
			consecutiveLeaderSamples = 0;
			lastAnnouncedLeader.clear();
			elimBurstWindowStart = {};
			elimBurstCount = 0;
			lastSampleEliminatedCount = 0;
			sentFinished1st = false;
			sentNearFinishAlert = false;
			wasEndTimerActive = false;
			wasSelfInRace = false;
			wasSelfAlive = false;
			selfFinishedOrElimReported = false;
			lastSelfRank = 0;
			lastDigestSignature.clear();
			lastAutoCamStory.clear();
			seenFeedEntries.clear();
		}

		void ResetAll()
		{
			lastJoinReportTime = {};
			lastReportedJoinedPlayers = 0;
			ResetLiveRace();
		}
	};

	static RaceTelemetryState telemetry;

	static std::chrono::steady_clock::time_point raceCommentaryReadyTime{};
	static std::chrono::steady_clock::time_point raceStartActionsReadyTime{};
	static bool raceStartedActionsRegistered = false;
	static bool communitySearchActionsRegistered = false;
	static bool communitySelectIndexActionRegistered = false;
	static bool hasPerformedCommunitySearch = false;
	static int raceFinishStep = 0;
	static std::chrono::steady_clock::time_point raceFinishStepTime{};
	static std::chrono::steady_clock::time_point raceFinishDeadline{};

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
	static bool pendingExitResultsUnregistered = false;
	static PendingAction pendingExitAction{};
	static std::chrono::steady_clock::time_point pendingExitMinWaitTime{};
	static std::chrono::steady_clock::time_point pendingExitNextPollTime{};
	static std::chrono::steady_clock::time_point pendingExitDetectedMenuTime{};
	static std::chrono::steady_clock::time_point pendingExitDeadline{};
	static bool raceJoinActionsRegistered = false;
	static constexpr auto kPostLoadActionDelay = std::chrono::seconds(5);
	static constexpr float kDefaultRaceCameraDistance = 1500.0f;
	static constexpr float kMinRaceCameraDistance = 150.0f;
	static constexpr float kMaxRaceCameraDistance = 6000.0f;
	static float desiredRaceCameraDistance = kDefaultRaceCameraDistance;
	static bool bCustomCameraDistanceActive = false;
	static bool bCinematicCameraActive = false;
	static std::chrono::steady_clock::time_point nextCinematicCameraRetryTime{};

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

	static void ResetRaceSessionState(MarblesGameState& state, bool bResetMaxLobbySize)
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

	static bool TelemetryEqualsIgnoreCase(const std::string& a, const std::string& b)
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

	static bool EmitRaceContext(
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

	static std::string FormatRacerCompact(const LiveRacerInfo& racer, bool bIsLapsMode, int requiredLaps)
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

	static std::string BuildRaceOpeningBriefing(const LiveRaceSnapshot& snap)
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
			if (snap.bIsLapsMode)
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

	static std::string BuildLiveRaceDigest(
		const LiveRaceSnapshot& snap,
		const std::string& newStory,
		const std::vector<std::string>& newFeedItems,
		std::string& outSignature)
	{
		std::string sig = std::to_string(snap.AliveCount) + "/" +
			std::to_string(snap.FinishedCount) + "/" +
			std::to_string(snap.EliminatedCount) + "|" +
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

				if (!FocusMarbleAtPositionSmooth(focusPosition, 0.85f))
				{
					PressKey(focusKey);
				}
				if (bCustomCameraDistanceActive)
				{
					SetFocusCameraDistance(desiredRaceCameraDistance);
				}

				bSuccess = true;
				resp = GetPositionFocusSummary(focusPosition);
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
				state.bIsLoadingScreen.store(false, std::memory_order_release);
			}
			else
			{
				const auto now = std::chrono::steady_clock::now();
				if (now >= pendingExitNextPollTime)
				{
					pendingExitNextPollTime = now + std::chrono::milliseconds(150);

					const bool bMapSelectActive = Mode_Menu::IsRaceMapSelectionActive();
					const bool bExpSelectorActive = !bMapSelectActive && Mode_Menu::IsExperienceSelectorActive();
					if ((bMapSelectActive || bExpSelectorActive) &&
						pendingExitDetectedMenuTime == std::chrono::steady_clock::time_point{})
					{
						pendingExitDetectedMenuTime = now;
						Logger::Printf("[STAGE 8] Main menu UI detected; waiting 5s loading delay before enabling actions...\n");
					}

					const bool bPostLoadDelayElapsed =
						(now >= pendingExitMinWaitTime) &&
						(pendingExitDetectedMenuTime != std::chrono::steady_clock::time_point{}) &&
						(now >= pendingExitDetectedMenuTime + kPostLoadActionDelay);

					bool bMapsStillLoading = false;
					if (bPostLoadDelayElapsed && bMapSelectActive)
					{
						Mode_Menu::ERaceMapCategory activeCat = Mode_Menu::ERaceMapCategory::Standard;
						if (Mode_Menu::GetCurrentRaceMapCategory(activeCat))
						{
							bMapsStillLoading = Mode_Menu::IsRaceCategoryLoading(activeCat);
						}
					}

					if (bPostLoadDelayElapsed &&
						(bExpSelectorActive || (bMapSelectActive && (!bMapsStillLoading || now >= pendingExitDeadline))))
					{
						if (bMapSelectActive)
						{
							const bool bAlreadyUnregistered = pendingExitResultsUnregistered;
							completedExitAction = std::move(pendingExitAction);
							ResetRaceSessionState(state, true);
							if (bAlreadyUnregistered)
							{
								lastState = static_cast<ENeuroState>(-1);
							}
							state.CurrentState.store(STAGE_Race_Map_Select, std::memory_order_release);
							currentState = STAGE_Race_Map_Select;
							bSendCompletedExitResult = true;
							bCompletedExitSuccess = true;
							completedExitResp = "I have returned to the race track selection menu.";
							Logger::Printf("[STAGE 8] Race map selection ready after loading delay; transitioning to STAGE_Race_Map_Select.\n");
						}
						else
						{
							const ENeuroState prevStageForUnreg = pendingExitResultsUnregistered
								? static_cast<ENeuroState>(-1)
								: lastState;
							completedExitAction = std::move(pendingExitAction);
							ResetRaceSessionState(state, true);
							state.CurrentState.store(STAGE_Gamemode_Select, std::memory_order_release);
							RegisterAnAction(EActionRegistry::Unregister, prevStageForUnreg, STAGE_Gamemode_Select, client);
							RegisterAnAction(EActionRegistry::Register, prevStageForUnreg, STAGE_Gamemode_Select, client);
							client.sendContext("We are at the game mode selection screen. Please select the gamemode for chat to play!", true);
							lastState = STAGE_Gamemode_Select;
							if (completedExitAction.HasNeuroResponse)
							{
								client.sendActionResultById(completedExitAction.ResponseId, true, "I have returned to the gamemode selection menu.");
							}
							Logger::Printf("[STAGE 8] Experience selector ready after loading delay; transitioning to STAGE_Gamemode_Select.\n");
							return;
						}
					}
					else if (now >= pendingExitDeadline)
					{
						if (Mode_Menu::IsMainMenuWorldActive())
						{
							const bool bAlreadyUnregistered = pendingExitResultsUnregistered;
							completedExitAction = std::move(pendingExitAction);
							ResetRaceSessionState(state, true);
							if (bAlreadyUnregistered)
							{
								lastState = static_cast<ENeuroState>(-1);
							}
							state.CurrentState.store(STAGE_Race_Map_Select, std::memory_order_release);
							currentState = STAGE_Race_Map_Select;
							bSendCompletedExitResult = true;
							bCompletedExitSuccess = true;
							completedExitResp = "Returned to the main menu world.";
							Logger::Printf("[STAGE 8] Main menu world active at exit deadline; transitioning to STAGE_Race_Map_Select.\n");
						}
						else
						{
							const bool bNeedReregisterResults = pendingExitResultsUnregistered;
							Logger::Printf("[STAGE 8] Timed out waiting for race menu to load after clicking Return to Race Menu.\n");
							CancelPendingExitToMenu(client, "Timed out waiting to return to the race menu.");
							state.bIsLoadingScreen.store(false, std::memory_order_release);
							if (bNeedReregisterResults)
							{
								RegisterAnAction(EActionRegistry::Register, static_cast<ENeuroState>(-1), STAGE_Race_Game_At_Results, client);
							}
						}
					}
				}
			}
		}

		if (currentState == STAGE_Race_Game_Joining)
		{
			if (IsRaceJoinable() && lastState == STAGE_Race_Game_Joining)
			{
				state.bIsLoadingScreen.store(false, std::memory_order_release);
				if (!raceJoinActionsRegistered)
				{
					raceJoinActionsRegistered = true;
					RegisterAnAction(EActionRegistry::Register, static_cast<ENeuroState>(-1), STAGE_Race_Game_Joining, client);
				}
				if (!joinableSent)
				{
					std::string lobbyInfo = GetRaceLobbyContextInfo();
					std::string joinMsg = "The race has loaded and the lobby is open for !play!";
					if (!lobbyInfo.empty())
						joinMsg += " [" + lobbyInfo + "]";
					else
						joinMsg += GetRaceModeJoinInfo();

					client.sendContext(joinMsg, false);
					joinableSent = true;
				}
			}
		}
		else if (!pendingExitToMenu && state.bIsLoadingScreen.load(std::memory_order_acquire))
		{
			state.bIsLoadingScreen.store(false, std::memory_order_release);
		}

		if ((currentState == STAGE_Race_Game_Waiting) && !lobbyFull)
		{
			const auto lobbyNow = std::chrono::steady_clock::now();
			const int totalJoined = GetRaceTotalPlayerCount();
			joinedPlayers = totalJoined;

			if (maxLobbySize > 0 && totalJoined >= maxLobbySize)
			{
				char buffer[256];
				snprintf(buffer, sizeof(buffer),
					"The lobby is full (%d/%d players joined)! Ready to start the race.",
					totalJoined, maxLobbySize);
				client.sendContext(std::string(buffer), false);
				telemetry.lastReportedJoinedPlayers = totalJoined;
				telemetry.lastJoinReportTime = lobbyNow;
				lobbyFull = true;
			}
			else if (totalJoined > telemetry.lastReportedJoinedPlayers)
			{
				const int delta = totalJoined - telemetry.lastReportedJoinedPlayers;
				const bool bFirstJoin = (telemetry.lastReportedJoinedPlayers == 0);
				const bool bMilestone = (delta >= 5);
				const bool bCooldownReady = (telemetry.lastJoinReportTime != std::chrono::steady_clock::time_point{}) &&
					((lobbyNow - telemetry.lastJoinReportTime) >= std::chrono::seconds(4));

				if (bFirstJoin || bMilestone || bCooldownReady)
				{
					char buffer[256];
					if (maxLobbySize > 0)
					{
						snprintf(buffer, sizeof(buffer),
							"Lobby update: %d of %d player(s) joined so far.",
							totalJoined, maxLobbySize);
					}
					else
					{
						snprintf(buffer, sizeof(buffer),
							"Lobby update: %d player(s) joined so far.",
							totalJoined);
					}

					client.sendContext(std::string(buffer), true);
					telemetry.lastReportedJoinedPlayers = totalJoined;
					telemetry.lastJoinReportTime = lobbyNow;
				}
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
				client.sendContext("Loading into the race map... The lobby will open shortly.", true);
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
			if (bCinematicCameraActive)
			{
				UpdateCinematicCamera(bCustomCameraDistanceActive, desiredRaceCameraDistance);
			}
			else if (raceStartedActionsRegistered && now >= nextCinematicCameraRetryTime)
			{
				std::string cineTargetName;
				if (SetCinematicCameraEnabled(true, &cineTargetName))
				{
					bCinematicCameraActive = true;
					Logger::Printf("[STAGE 6] Cinematic camera enabled (target=%s).\n",
						cineTargetName.empty() ? "<leader>" : cineTargetName.c_str());
				}
				else
				{
					nextCinematicCameraRetryTime = now + std::chrono::seconds(1);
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
				if (actSetCameraDistance) actionsToRegister.push_back(*actSetCameraDistance);
				if (Audio_Radio::actSetRadioStation) actionsToRegister.push_back(*Audio_Radio::actSetRadioStation);

				client.sendRegisterActions(actionsToRegister);

				std::string cineTargetName;
				if (SetCinematicCameraEnabled(true, &cineTargetName))
				{
					bCinematicCameraActive = true;
					Logger::Printf("[STAGE 6] Cinematic camera auto-enabled at race start (target=%s).\n",
						cineTargetName.empty() ? "<leader>" : cineTargetName.c_str());
				}
				else
				{
					nextCinematicCameraRetryTime = now + std::chrono::seconds(1);
					Logger::Printf("[STAGE 6] Warning: Could not enable cinematic camera at race start; will retry.\n");
				}

				LiveRaceSnapshot openingSnap;
				CollectLiveRaceSnapshot(state.ActiveCharacterName, openingSnap);
				client.sendContext(BuildRaceOpeningBriefing(openingSnap), true);
				telemetry.lastContextSentTime = now;
				telemetry.lastDigestSentTime = now;
				if (openingSnap.bValid)
				{
					telemetry.wasSelfInRace = openingSnap.bSelfInRace;
					telemetry.wasSelfAlive = openingSnap.bSelfAlive;
					telemetry.lastSelfRank = openingSnap.SelfRank;
					telemetry.lastSampleEliminatedCount = openingSnap.EliminatedCount;
					telemetry.wasEndTimerActive = openingSnap.bEndTimerActive;
				}
				raceStartedActionsRegistered = true;
			}

			std::string finishReason;
			if (!bIsWaitingForResults &&
				(raceStartedActionsRegistered || IsRaceWinnerWidgetVisible() || IsRaceResultsWidgetVisible()) &&
				IsRaceActuallyFinished(&finishReason))
			{
				Logger::Printf("[STAGE 6->7] Race finish detected (%s).\n", finishReason.c_str());
				if (bCinematicCameraActive)
				{
					bCinematicCameraActive = false;
					SetCinematicCameraEnabled(false);
				}
				state.CurrentState.store(STAGE_Race_Game_Finished, std::memory_order_release);
				raceFinishStep = 0;
				break;
			}

			if (now < telemetry.nextTelemetrySampleTime)
			{
				break;
			}
			telemetry.nextTelemetrySampleTime = now + std::chrono::seconds(1);

			LiveRaceSnapshot snap;
			if (!CollectLiveRaceSnapshot(state.ActiveCharacterName, snap) || !snap.bValid)
			{
				break;
			}

			// 1. Track elimination deltas over a 2.5s rolling window
			const int prevEliminatedCount = telemetry.lastSampleEliminatedCount;
			const bool bElimIncreasedThisTick = (snap.EliminatedCount > prevEliminatedCount);
			if (bElimIncreasedThisTick)
			{
				const int delta = snap.EliminatedCount - prevEliminatedCount;
				if (telemetry.elimBurstWindowStart == std::chrono::steady_clock::time_point{} ||
					(now - telemetry.elimBurstWindowStart) > std::chrono::milliseconds(2500))
				{
					telemetry.elimBurstWindowStart = now;
					telemetry.elimBurstCount = delta;
				}
				else
				{
					telemetry.elimBurstCount += delta;
				}
			}
			telemetry.lastSampleEliminatedCount = snap.EliminatedCount;

			// 2. Collect unseen HUD story / event feed highlights
			std::string newStory;
			if (!snap.AutoCameraStory.empty() && snap.AutoCameraStory != telemetry.lastAutoCamStory)
			{
				newStory = snap.AutoCameraStory;
				telemetry.lastAutoCamStory = snap.AutoCameraStory;
			}

			std::vector<std::string> newFeedItems;
			for (const auto& feedMsg : snap.FeedMessages)
			{
				if (std::find(telemetry.seenFeedEntries.begin(), telemetry.seenFeedEntries.end(), feedMsg) ==
					telemetry.seenFeedEntries.end())
				{
					newFeedItems.push_back(feedMsg);
					telemetry.seenFeedEntries.push_back(feedMsg);
					if (telemetry.seenFeedEntries.size() > 24)
					{
						telemetry.seenFeedEntries.erase(telemetry.seenFeedEntries.begin());
					}
				}
			}

			// 3. Leader tracking with 3-sample hysteresis
			const std::string polledLeader = !snap.TopRacers.empty() ? snap.TopRacers[0].Name : "";
			if (!polledLeader.empty())
			{
				if (TelemetryEqualsIgnoreCase(polledLeader, telemetry.observedLeader))
				{
					telemetry.consecutiveLeaderSamples++;
				}
				else
				{
					telemetry.previousLeader = telemetry.observedLeader;
					telemetry.observedLeader = polledLeader;
					telemetry.consecutiveLeaderSamples = 1;
				}
			}

			auto isInTopRacers = [&snap](const std::string& name) -> bool
			{
				if (name.empty())
					return false;
				for (const auto& r : snap.TopRacers)
				{
					if (TelemetryEqualsIgnoreCase(r.Name, name))
						return true;
				}
				return false;
			};

			const bool bLeaderEliminated =
				(snap.FinishedCount == 0) &&
				(bElimIncreasedThisTick || telemetry.elimBurstCount > 0) &&
				!telemetry.lastAnnouncedLeader.empty() &&
				!TelemetryEqualsIgnoreCase(polledLeader, telemetry.lastAnnouncedLeader) &&
				!isInTopRacers(telemetry.lastAnnouncedLeader);

			// 4. Self (Neuro) transition detection
			bool bSelfJustFinished = false;
			bool bSelfJustEliminated = false;
			if (telemetry.wasSelfAlive && !snap.bSelfAlive && !telemetry.selfFinishedOrElimReported)
			{
				if (snap.FinishedCount > 0 && snap.SelfRank > 0 && snap.SelfRank <= snap.FinishedCount)
				{
					bSelfJustFinished = true;
					telemetry.selfFinishedOrElimReported = true;
				}
				else if ((snap.EliminatedCount > 0 && snap.FinishedCount == 0) ||
						 (bElimIncreasedThisTick && snap.SelfRank == 0))
				{
					bSelfJustEliminated = true;
					telemetry.selfFinishedOrElimReported = true;
				}
			}

			// 5. Priority event dispatch (at most one primary context message per sample)
			bool bSentEvent = false;

			// Priority 1: First-place finisher (critical milestone)
			if (!telemetry.sentFinished1st && snap.FinishedCount >= 1)
			{
				std::string winner = !snap.WinnerName.empty() ? snap.WinnerName : GetFirstPlaceFinishedPlayer();
				if (!winner.empty())
				{
					std::string msg = "FIRST PLACE FINISHER: " + winner + " crossed the finish line";
					if (!snap.WinnerTimeText.empty())
					{
						msg += " (" + snap.WinnerTimeText + ")";
					}
					msg += "! ";
					msg += std::to_string(snap.AliveCount) + " marble(s) still racing.";
					if (EmitRaceContext(client, msg, false, true, now))
					{
						telemetry.sentFinished1st = true;
						bSentEvent = true;
					}
				}
			}

			// Priority 2: Force race end countdown timer started
			if (!bSentEvent && snap.bEndTimerActive && !telemetry.wasEndTimerActive)
			{
				std::string msg = "Final countdown timer started (" + snap.EndTimerText + " remaining)! " +
					std::to_string(snap.AliveCount) + " marble(s) still on the course.";
				if (EmitRaceContext(client, msg, false, true, now))
				{
					bSentEvent = true;
				}
			}

			// Priority 3: Mass elimination burst (>= 4 in 2.5s window)
			if (!bSentEvent && telemetry.elimBurstCount >= 4)
			{
				std::string msg = "Obstacle wipeout: " + std::to_string(telemetry.elimBurstCount) +
					" marbles were just eliminated! " + std::to_string(snap.AliveCount) + " still racing";
				if (bLeaderEliminated)
				{
					msg += " (former leader " + telemetry.lastAnnouncedLeader + " was knocked out!)";
				}
				else if (bSelfJustEliminated)
				{
					msg += " (your marble got knocked out too!)";
				}
				msg += ".";

				const bool bLoud = (telemetry.elimBurstCount >= 5) || bLeaderEliminated || bSelfJustEliminated;
				if (EmitRaceContext(client, msg, !bLoud, false, now))
				{
					if (bLeaderEliminated && !polledLeader.empty())
					{
						telemetry.lastAnnouncedLeader = telemetry.observedLeader;
						telemetry.lastLeadChangeTime = now;
					}
					telemetry.elimBurstCount = 0;
					bSentEvent = true;
				}
			}

			// Priority 4: Leader eliminated without finishing
			if (!bSentEvent && bLeaderEliminated && !polledLeader.empty() && telemetry.consecutiveLeaderSamples >= 2)
			{
				std::string msg = "Huge upset! Leader " + telemetry.lastAnnouncedLeader +
					" was eliminated! " + polledLeader + " inherits 1st place";
				if (snap.TopRacers.size() >= 2 && snap.LeadGapMeters >= 0.0f)
				{
					char gapBuf[64];
					snprintf(gapBuf, sizeof(gapBuf), " with %s %.1fm behind",
						snap.TopRacers[1].Name.c_str(), snap.LeadGapMeters);
					msg += gapBuf;
				}
				msg += ".";

				if (EmitRaceContext(client, msg, false, false, now))
				{
					telemetry.lastAnnouncedLeader = telemetry.observedLeader;
					telemetry.lastLeadChangeTime = now;
					bSentEvent = true;
				}
			}

			// Priority 5: Final stretch alert (non-Laps race, leader within 35m of finish line)
			if (!bSentEvent &&
				!snap.bIsLapsMode &&
				snap.FinishedCount == 0 &&
				!telemetry.sentNearFinishAlert &&
				!snap.TopRacers.empty() &&
				snap.TopRacers[0].DistanceToFinishMeters >= 0.0f &&
				snap.TopRacers[0].DistanceToFinishMeters <= 35.0f)
			{
				char distBuf[64];
				snprintf(distBuf, sizeof(distBuf), "%.0fm", snap.TopRacers[0].DistanceToFinishMeters);
				std::string msg = std::string("Final stretch! ") + snap.TopRacers[0].Name +
					" is only " + distBuf + " from the finish line";
				if (snap.TopRacers.size() >= 2 && snap.LeadGapMeters >= 0.0f && snap.LeadGapMeters <= 15.0f)
				{
					char chaseBuf[64];
					snprintf(chaseBuf, sizeof(chaseBuf), ", with %s just %.1fm behind",
						snap.TopRacers[1].Name.c_str(), snap.LeadGapMeters);
					msg += chaseBuf;
				}
				msg += "!";

				if (EmitRaceContext(client, msg, false, false, now))
				{
					telemetry.sentNearFinishAlert = true;
					bSentEvent = true;
				}
			}

			// Priority 6: Confirmed lead change (before anyone finishes)
			if (!bSentEvent &&
				snap.FinishedCount == 0 &&
				!polledLeader.empty() &&
				telemetry.consecutiveLeaderSamples >= 3 &&
				!TelemetryEqualsIgnoreCase(telemetry.observedLeader, telemetry.lastAnnouncedLeader) &&
				(telemetry.lastLeadChangeTime == std::chrono::steady_clock::time_point{} ||
				 (now - telemetry.lastLeadChangeTime) >= std::chrono::seconds(6)))
			{
				std::string msg;
				if (!telemetry.lastAnnouncedLeader.empty())
				{
					msg = telemetry.observedLeader + " overtook " + telemetry.lastAnnouncedLeader + " for 1st place";
				}
				else
				{
					msg = telemetry.observedLeader + " has taken the early lead in 1st place";
				}

				if (snap.TopRacers.size() >= 2)
				{
					msg += ", ahead of " + snap.TopRacers[1].Name;
					if (snap.LeadGapMeters >= 0.0f)
					{
						char gapBuf[32];
						snprintf(gapBuf, sizeof(gapBuf), " by %.1fm", snap.LeadGapMeters);
						msg += gapBuf;
					}
				}
				msg += "!";

				if (EmitRaceContext(client, msg, false, false, now))
				{
					telemetry.lastAnnouncedLeader = telemetry.observedLeader;
					telemetry.lastLeadChangeTime = now;
					bSentEvent = true;
				}
			}

			// Priority 7: Self (Neuro) marble milestones
			const bool bSelfTookLead = snap.bSelfInRace && snap.bSelfAlive && snap.SelfRank == 1 && telemetry.lastSelfRank != 1;
			const bool bSelfTop3 = snap.bSelfInRace && snap.bSelfAlive && snap.SelfRank > 0 && snap.SelfRank <= 3 &&
				(telemetry.lastSelfRank == 0 || telemetry.lastSelfRank > 3);
			if (!bSentEvent &&
				snap.bSelfInRace &&
				(bSelfJustFinished || bSelfJustEliminated || bSelfTookLead || bSelfTop3) &&
				(bSelfJustFinished || bSelfJustEliminated ||
				 telemetry.lastSelfContextTime == std::chrono::steady_clock::time_point{} ||
				 (now - telemetry.lastSelfContextTime) >= std::chrono::seconds(8)))
			{
				std::string msg;
				if (bSelfJustFinished)
				{
					msg = "Your marble crossed the finish line in #" + std::to_string(snap.SelfRank) + " place!";
				}
				else if (bSelfJustEliminated)
				{
					msg = "Your marble was eliminated! (" + std::to_string(snap.AliveCount) + " marbles still racing.)";
				}
				else if (bSelfTookLead)
				{
					msg = "Your marble just moved into 1st place!";
				}
				else
				{
					msg = "Your marble climbed into the Top 3 (currently #" + std::to_string(snap.SelfRank) + ")!";
				}

				const bool bLoudSelf = bSelfJustFinished || bSelfJustEliminated || bSelfTookLead;
				if (EmitRaceContext(client, msg, !bLoudSelf, false, now))
				{
					telemetry.lastSelfContextTime = now;
					bSentEvent = true;
				}
			}

			// Priority 8: Close 1st/2nd battle
			if (!bSentEvent &&
				snap.FinishedCount == 0 &&
				snap.TopRacers.size() >= 2 &&
				snap.LeadGapMeters >= 0.0f &&
				snap.LeadGapMeters <= 6.0f &&
				(telemetry.lastBattleContextTime == std::chrono::steady_clock::time_point{} ||
				 (now - telemetry.lastBattleContextTime) >= std::chrono::seconds(15)))
			{
				char msgBuf[256];
				snprintf(msgBuf, sizeof(msgBuf),
					"Close battle for 1st: %s leads %s by just %.1fm!",
					snap.TopRacers[0].Name.c_str(),
					snap.TopRacers[1].Name.c_str(),
					snap.LeadGapMeters);
				if (EmitRaceContext(client, std::string(msgBuf), true, false, now))
				{
					telemetry.lastBattleContextTime = now;
					bSentEvent = true;
				}
			}

			// Priority 9: Smart periodic situation digest (every >=14s, skipped if unchanged or recent event)
			if (!bSentEvent &&
				(telemetry.lastDigestSentTime == std::chrono::steady_clock::time_point{} ||
				 (now - telemetry.lastDigestSentTime) >= std::chrono::seconds(14)) &&
				(telemetry.lastContextSentTime == std::chrono::steady_clock::time_point{} ||
				 (now - telemetry.lastContextSentTime) >= std::chrono::seconds(10)))
			{
				std::string signature;
				std::string digest = BuildLiveRaceDigest(snap, newStory, newFeedItems, signature);
				if (!digest.empty() && signature != telemetry.lastDigestSignature)
				{
					if (EmitRaceContext(client, digest, true, false, now))
					{
						telemetry.lastDigestSentTime = now;
						telemetry.lastDigestSignature = std::move(signature);
					}
				}
			}

			telemetry.wasEndTimerActive = snap.bEndTimerActive;
			telemetry.wasSelfInRace = snap.bSelfInRace;
			telemetry.wasSelfAlive = snap.bSelfAlive;
			if (snap.SelfRank > 0)
			{
				telemetry.lastSelfRank = snap.SelfRank;
			}
			break;
		}


		case STAGE_Race_Game_Finished:
		{
			auto now = std::chrono::steady_clock::now();
			if (raceFinishStep == 0)
			{
				raceFinishStepTime = now + std::chrono::seconds(3);
				raceFinishDeadline = now + std::chrono::seconds(12);
				raceFinishStep = 1;
			}
			else if (raceFinishStep == 1 && now >= raceFinishStepTime)
			{
				if (IsRaceResultsWidgetVisible())
				{
					Logger::Printf("[Action]: Race results screen already visible.\n");
					raceFinishStepTime = now + std::chrono::milliseconds(500);
					raceFinishDeadline = now + std::chrono::seconds(5);
					raceFinishStep = 2;
				}
				else if (ForceProceedToResults())
				{
					Logger::Printf("[Action]: Race finished, continue button pressed.\n");
					raceFinishStepTime = now + std::chrono::seconds(1);
					raceFinishDeadline = now + std::chrono::seconds(6);
					raceFinishStep = 2;
				}
				else if (now >= raceFinishDeadline)
				{
					Logger::Printf("[Action]: Timed out waiting for visible RaceWinnerWidgetY2; checking results screen directly.\n");
					raceFinishStepTime = now;
					raceFinishDeadline = now + std::chrono::seconds(2);
					raceFinishStep = 2;
				}
				else
				{
					raceFinishStepTime = now + std::chrono::milliseconds(200);
				}
			}
			else if (raceFinishStep == 2 && now >= raceFinishStepTime)
			{
				if (!HasRaceResultsPopulated() && now < raceFinishDeadline)
				{
					raceFinishStepTime = now + std::chrono::milliseconds(200);
					break;
				}

				std::string top10 = ProcessRaceResults(10);
				LiveRaceSnapshot endSnap;
				CollectLiveRaceSnapshot(state.ActiveCharacterName, endSnap);

				std::string msg = "The race";
				if (endSnap.bValid && !endSnap.MapName.empty())
				{
					msg.append(" on ");
					msg.append(endSnap.MapName);
				}
				msg.append(" has finished! Out of ");
				msg.append(std::to_string(GetRaceTotalPlayerCount()));
				msg.append(" players, ");
				msg.append(std::to_string(GetRaceFinishedPlayerCount()));
				msg.append(" finished and ");
				msg.append(std::to_string(GetRaceDeadPlayerCount()));
				msg.append(" were eliminated. Top 10 results:\n");
				msg.append(top10);
				client.sendContext(msg, false);

				// Destroy the saved UE pointers
				state.ActiveMassModifiers.clear();
				state.ActiveSizeModifiers.clear();
				state.IsGravityModified = false;

				raceFinishStep = 0;
				raceFinishDeadline = {};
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
