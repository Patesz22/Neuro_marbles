#pragma once
#include "Gamemodes/GameModes.h"
#include "Core/Common.h"
#include "Gamemodes/Menu/Menu.h"
#include "Gamemodes/Race/Race.h"
#include "Core/Utils.h"

#include <chrono>
#include <string>
#include <vector>

extern ENeuroState lastState;

namespace Mode_Race::Session
{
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

		// Batched elimination accumulation (waits for >=10 deaths + wave settle to emit fewer, larger silent contexts)
		std::chrono::steady_clock::time_point elimBurstWindowStart{};
		std::chrono::steady_clock::time_point elimLastIncreaseTime{};
		std::chrono::steady_clock::time_point lastElimContextTime{};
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
			elimLastIncreaseTime = {};
			lastElimContextTime = {};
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

	enum class EPendingMapOp
	{
		None,
		Randomize,
		SwitchCategory,
		CommunitySearch
	};

	inline constexpr auto kPostLoadActionDelay = std::chrono::seconds(5);
	inline constexpr float kDefaultRaceCameraDistance = 1500.0f;
	inline constexpr float kMinRaceCameraDistance = 150.0f;
	inline constexpr float kMaxRaceCameraDistance = 6000.0f;

	extern int joinedPlayers;
	extern bool lobbyFull;
	extern bool joinableSent;
	extern int maxLobbySize;
	extern bool bIsWaitingForResults;

	extern RaceTelemetryState telemetry;

	extern std::chrono::steady_clock::time_point raceCommentaryReadyTime;
	extern std::chrono::steady_clock::time_point raceStartActionsReadyTime;
	extern bool raceStartedActionsRegistered;
	extern bool communitySearchActionsRegistered;
	extern bool communitySelectIndexActionRegistered;
	extern bool hasPerformedCommunitySearch;
	extern int raceFinishStep;
	extern std::chrono::steady_clock::time_point raceFinishStepTime;
	extern std::chrono::steady_clock::time_point raceFinishDeadline;

	extern EPendingMapOp pendingMapOp;
	extern Mode_Menu::ERaceMapCategory pendingMapCategory;
	extern PendingAction pendingMapAction;
	extern std::chrono::steady_clock::time_point pendingMapMinWaitTime;
	extern std::chrono::steady_clock::time_point pendingMapDeadline;
	extern bool pendingSearchSawLoading;
	extern bool pendingSearchWasReset;
	extern std::string pendingSearchQuery;

	extern bool pendingExitToMenu;
	extern bool pendingExitResultsUnregistered;
	extern PendingAction pendingExitAction;
	extern std::chrono::steady_clock::time_point pendingExitMinWaitTime;
	extern std::chrono::steady_clock::time_point pendingExitNextPollTime;
	extern std::chrono::steady_clock::time_point pendingExitDetectedMenuTime;
	extern std::chrono::steady_clock::time_point pendingExitDeadline;
	extern bool raceJoinActionsRegistered;

	extern float desiredRaceCameraDistance;
	extern bool bCustomCameraDistanceActive;
	extern bool bCinematicCameraActive;
	extern std::chrono::steady_clock::time_point nextCinematicCameraRetryTime;

	void SyncCommunitySelectIndexAction(NeuroMarbles& client, size_t totalCount);
	void SyncCommunityActionsForCategory(NeuroMarbles& client, Mode_Menu::ERaceMapCategory category);
	std::string FormatSelectedMapSummary(Mode_Menu::ERaceMapCategory category, const Mode_Menu::RandomizeMapResult& res);
	bool FinishRandomizeNow(NeuroMarbles& client, MarblesGameState& state, Mode_Menu::ERaceMapCategory category, const PendingAction& action, std::string& outResp);
	std::string FormatCommunityMapListMessage(
		const std::vector<Mode_Menu::CommunityMapInfo>& maps,
		size_t totalCount,
		bool bIsSearchResult,
		bool bWasReset = false,
		const std::string& filterQuery = "");
	bool FinishSwitchCategoryNow(NeuroMarbles& client, Mode_Menu::ERaceMapCategory category, bool bAlreadySelected, std::string& outResp);
	bool FinishCommunitySearchNow(NeuroMarbles& client, std::string& outResp, bool bWasReset, const std::string& query);
	void ResetRaceSessionState(MarblesGameState& state, bool bResetMaxLobbySize);
	bool TelemetryEqualsIgnoreCase(const std::string& a, const std::string& b);
	bool EmitRaceContext(
		NeuroMarbles& client,
		const std::string& msg,
		bool bSilent,
		bool bBypassSpacing,
		std::chrono::steady_clock::time_point now);
	std::string FormatRacerCompact(const LiveRacerInfo& racer, bool bIsLapsMode, int requiredLaps);
	std::string BuildRaceOpeningBriefing(const LiveRaceSnapshot& snap);
	std::string BuildLiveRaceDigest(
		const LiveRaceSnapshot& snap,
		const std::string& newStory,
		const std::vector<std::string>& newFeedItems,
		std::string& outSignature);
	void ClearCooldown(const char* cooldownKey);
}
