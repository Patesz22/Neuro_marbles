#pragma once
#include "Core/Common.h"

namespace Mode_Menu
{
	enum class ERaceMapCategory
	{
		Standard,
		Laps,
		Community
	};

	struct RandomizeMapResult
	{
		bool bSuccess = false;
		std::string MapName;
		std::string CreatorName;
		std::string ErrorMessage;
	};

	struct CommunityMapInfo
	{
		int32_t MapId = 0;
		std::string MapName;
		std::string CreatorName;
		float Rating = 0.0f;
		int32_t TotalRaces = 0;
	};

	struct CommunitySearchStartResult
	{
		bool bStarted = false;
		bool bCompletedSynchronously = false;
		bool bUsedLocalFilter = false;
		bool bWasReset = false;
		bool bSawLoading = false;
		std::string AppliedQuery;
		std::string ErrorMessage;
	};

	bool ClickGenericButton(const std::string& buttonName, bool bBailOutInstantly = false);
	bool SelectExperienceCard(const std::string& targetModeName);
	std::string ClickRandomizeButton();

	bool TryParseRaceMapCategory(const std::string& rawType, ERaceMapCategory& outCategory);
	const char* RaceMapCategoryToString(ERaceMapCategory category);
	bool GetCurrentRaceMapCategory(ERaceMapCategory& outCategory);
	bool SwitchToRaceMapCategory(ERaceMapCategory targetCategory, bool* outDidSwitch = nullptr);
	bool AreRaceMapsReady(ERaceMapCategory targetCategory);
	bool IsRaceCategoryLoading(ERaceMapCategory targetCategory);
	bool IsCommunityMapsFetching();
	void ClearCommunityMapFilter();
	bool SyncCommunityManualUiReset();
	std::string GetActiveCommunityMapFilter();
	CommunitySearchStartResult StartCommunityMapSearch(const std::string& query);
	size_t GetFilteredCommunityMapCount();
	std::vector<CommunityMapInfo> GetVisibleCommunityMaps(size_t maxResults = 25);
	RandomizeMapResult SelectCommunityMap(const std::string& mapName);
	RandomizeMapResult SelectCommunityMapByIndex(size_t zeroBasedIndex);
	RandomizeMapResult RandomizeRaceMap(ERaceMapCategory targetCategory);

	int GetMaxLobbySize();
	bool IsMainMenuWorldActive();
	bool IsRaceMapSelectionActive();
	bool IsExperienceSelectorActive();
}