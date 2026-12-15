#pragma once
#include "SDK.hpp"
#include "MOSAPI_classes.hpp"
#include "Core/Utils.h"

#include <vector>
#include <string>

namespace Mode_Race
{
	struct RaceResult
	{
		int Rank = 0;
		std::wstring PlayerName;
		int Score = 0;
		float RaceTime = 0.0f;
		bool bIsValid = false;
	};

	struct LiveRacerInfo
	{
		int Rank = 0;
		std::string Name;
		std::string StatText;
		std::string RecordDiffText;
		bool bHasActor = false;
		bool bIsLapsMarble = false;
		int Lap = 0;
		int Checkpoint = 0;
		int Health = 0;
		int MaxHealth = 0;
		float SpeedMetersPerSec = -1.0f;
		float DistanceToAheadMeters = -1.0f;
		float DistanceToFinishMeters = -1.0f;
	};

	enum class ETrackRouteSource : int
	{
		None = 0,
		RouteProvider,
		SplineActor,
		MapPieceChain,
		Checkpoints,
		MapTiles,
		DirectFallback
	};

	const char* TrackRouteSourceToString(ETrackRouteSource source);

	struct TrackPlacementEntry
	{
		int Rank = 0;
		std::string Name;
		SDK::AMarble* Marble = nullptr;
		bool bFinished = false;
		bool bEliminated = false;
		bool bIsLapsMarble = false;
		int Lap = 0;
		int Checkpoint = 0;
		float TrackDistanceLeftMeters = -1.0f;
		float TrackProgressNormalized = 0.0f;
		float SpeedMetersPerSec = -1.0f;
		float GapToAheadMeters = -1.0f;
	};

	struct InternalPlacementSnapshot
	{
		bool bValid = false;
		ETrackRouteSource RouteSource = ETrackRouteSource::None;
		float TotalTrackLengthMeters = 0.0f;
		int FinishedCount = 0;
		int ActiveCount = 0;
		std::vector<TrackPlacementEntry> Entries;
	};

	struct LiveRaceSnapshot
	{
		bool bValid = false;
		bool bRaceFinished = false;
		bool bIsLapsMode = false;
		bool bIsCommunityMap = false;
		bool bIsSurvivalMode = false;
		bool bWeightModeEnabled = false;
		int RequiredLaps = 0;
		int HighestLapCompleted = 0;
		int SurvivalPiecesSurvived = 0;
		int SurvivalSurvivorsRemaining = 0;
		float ElapsedSeconds = 0.0f;

		std::string MapName;
		std::string TrackRecordSummary;

		int TotalPlayers = 0;
		int FinishedCount = 0;
		int EliminatedCount = 0;
		int AliveCount = 0;

		bool bEndTimerActive = false;
		std::string EndTimerText;

		std::vector<LiveRacerInfo> TopRacers;
		float LeadGapMeters = -1.0f;
		float Top3SpreadMeters = -1.0f;

		bool bSelfInRace = false;
		bool bSelfAlive = false;
		int SelfRank = 0;
		int SelfLap = 0;
		float SelfSpeedMetersPerSec = -1.0f;
		float SelfDistanceToFinishMeters = -1.0f;

		std::string SpectatingName;
		int SpectatingRank = 0;
		float SpectatingSpeedMetersPerSec = -1.0f;

		std::string WinnerName;
		std::string WinnerTimeText;
		std::string AutoCameraStory;
		std::vector<std::string> FeedMessages;
		InternalPlacementSnapshot InternalPlacement;
	};

	bool StartRaceMatch();
	bool PressInGameButton(const std::string& buttonName);
	void ConfigureProceduralSurvivalSoloGrace(bool bBeforeRaceStart = false);

	int GetRaceTotalPlayerCount();
	int GetRaceDeadPlayerCount();
	int GetRaceFinishedPlayerCount();

	bool ForceProceedToResults(bool bForceEvenIfAwaiting = true);
	void CaptureWinnerWidgetResultsSnapshot();
	bool IsRaceWinnerWidgetVisible();
	bool IsRaceResultsWidgetVisible();
	bool HasRaceResultsPopulated();
	bool IsRaceActuallyFinished(std::string* outReason = nullptr);
	std::vector<RaceResult> ExtractLiveScoreboard(int maxPlayersToFetch);
	std::vector<RaceResult> ExtractResultsFromListView(int maxPlayersToFetch);
	std::string ProcessRaceResults(const int playersWanted);
	std::string GetFirstPlaceFinishedPlayer();

	bool SetFocusCameraDistance(float distance, std::string* outFocusedMarbleName = nullptr);
	int64_t GetCameraPlayerSwitchDelayRemainingMs();
	bool GetCameraPlacementGroupBounds(int& outCenterRank, int& outMinRank, int& outMaxRank);
	bool FocusMarbleAtPositionSmooth(int position, float blendTime = 0.85f, std::string* outSummary = nullptr);
	bool FocusRandomMarbleSmooth(float blendTime = 0.85f, std::string* outSummary = nullptr);
	bool FocusRandomMarbleInCurrentGroupSmooth(float blendTime = 0.85f, std::string* outSummary = nullptr);
	bool FocusMarbleByNameSmooth(const std::string& playerName, float blendTime = 0.85f, std::string* outSummary = nullptr);
	bool SetCinematicCameraEnabled(bool bEnable, std::string* outTargetName = nullptr);
	void UpdateCinematicCamera(bool bUseCustomDistance, float customDistance);
	void ResetCinematicCameraState();
	void NotifyCameraTwitchChatter(const std::string& username);
	void NotifyCameraMarbleModified(const std::string& username, const char* modifierKind);
	void SetCameraSelfCharacterName(const std::string& characterName);

	SDK::AMarbleRaceGameMode* GetMarbleGameMode();
	bool IsRaceJoinable();
	std::string GetRaceModeJoinInfo();
	std::string GetRaceLobbyContextInfo();
	std::string GetSpectatedPlayerName();
	std::string GetPositionFocusSummary(int position);
	bool UpdateInternalPlacementList(InternalPlacementSnapshot* outSnapshot = nullptr, bool bForceRebuildRoute = false);
	const InternalPlacementSnapshot& GetInternalPlacementList();
	bool GetInternalTrackDistanceLeftMeters(SDK::AMarble* marble, float& outDistanceMeters, float* outNormalizedProgress = nullptr);
	SDK::AMarble* FindMarbleAtInternalPlacement(int position);
	void ResetInternalPlacementCache();
	bool CollectLiveRaceSnapshot(const std::string& selfCharacterName, LiveRaceSnapshot& outSnapshot);

	bool ClickNextRandomTrack();
	bool ClickReturnToRaceMenu();

	bool AutoScrollRaceResults(int searchTick);
	std::string GetJoinedPlayers(int amount, bool* outSuccess = nullptr);
	SDK::AMarble* FindMarble(const std::string& targetUsername);

	float ApplyGravity(float newGravity, bool* outApplied = nullptr);
	void ResetCachedRacePointers();
	bool AreRaceStartedActionsReady();
	void SetRaceStartedActionsRegistered(bool bRegistered);
}
