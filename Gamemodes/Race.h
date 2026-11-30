#pragma once
#include "main.h"
#include "MOSAPI_classes.hpp"
#include "misc.h"

//namespace MemoryHelpers
//{
//	extern bool SafeCopyMemory(void* destination, void* source, size_t size);
//}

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

	bool StartRaceMatch();
	bool PressInGameButton(const std::string& buttonName);

	int GetRaceTotalPlayerCount();
	int GetRaceDeadPlayerCount();
	int GetRaceFinishedPlayerCount();

	void ForceProceedToResults();
	std::vector<RaceResult> ExtractLiveScoreboard(int maxPlayersToFetch);
	std::vector<RaceResult> ExtractResultsFromListView(int maxPlayersToFetch);
	std::string ProcessRaceResults(const int playersWanted);
	std::string GetFirstPlaceFinishedPlayer();

	void TurnCamera();
	bool SetFocusCameraDistance(float distance);

	SDK::AMarbleRaceGameMode* GetMarbleGameMode();
	bool IsRaceJoinable();
	std::string GetRaceModeJoinInfo();
	std::string GetSpectatedPlayerName();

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
