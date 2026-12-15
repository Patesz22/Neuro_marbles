#pragma once
#include "Gamemodes/Race/Race.h"
#include "Core/Common.h"

namespace Mode_Race::Internal
{
	template <typename T>
	struct CachedUObject
	{
		T* Ptr = nullptr;
		int32_t Index = -1;

		void Reset()
		{
			Ptr = nullptr;
			Index = -1;
		}

		void Store(T* obj)
		{
			if (obj)
			{
				Ptr = obj;
				Index = obj->Index;
			}
			else
			{
				Reset();
			}
		}

		T* GetIfValid()
		{
			if (!Ptr || Index < 0 || !SDK::UObject::GObjects)
			{
				Reset();
				return nullptr;
			}

			if (Index >= SDK::UObject::GObjects->Num())
			{
				Reset();
				return nullptr;
			}

			SDK::UObject* liveObj = SDK::UObject::GObjects->GetByIndex(Index);
			if (liveObj != static_cast<SDK::UObject*>(Ptr))
			{
				Reset();
				return nullptr;
			}

			SDK::UClass* targetClass = T::StaticClass();
			if (!targetClass ||
				!MemoryHelpers::IsValidLiveUObject(liveObj) ||
				!liveObj->IsA(targetClass))
			{
				Reset();
				return nullptr;
			}

			return Ptr;
		}
	};

	SDK::APlayerController* GetLocalPlayerController();
	SDK::AMarbleRaceHUDY2* GetActiveMarbleHUD();
	SDK::URaceResultsWidgetY2* GetActiveRaceResultsWidget();
	SDK::UTopRacePositionsWidgetY2* GetActiveTopPositionsHUD();
	SDK::URaceWinnerWidgetY2* FindVisibleRaceWinnerWidget();

	int& GetResultsScrollIndexRef();

	std::string TrimAsciiWhitespace(std::string text);
	bool EqualsIgnoreCase(const std::string& a, const std::string& b);
	std::string ExtractMarbleNameUtf8(SDK::AMarble* Marble);
	std::string GetWidgetTextUtf8(SDK::UTextBlock* textBlock);
	int ParseRankNumber(const std::string& rankText, int fallbackRank);
	bool IsWidgetEffectivelyVisible(SDK::UWidget* widget);
	std::string FormatSecondsClean(float seconds);

	SDK::AMarbleRaceGameState* GetActiveRaceGameState(SDK::AMarbleRaceGameMode* GameMode);
	SDK::AFinishLine* GetFinishLineActor(SDK::AMarbleRaceGameMode* GameMode, SDK::AMarbleRaceGameState* GameState);
	std::string ResolveRaceMapName(SDK::AMarbleRaceGameMode* GameMode, SDK::AMarbleRaceGameState* GameState, SDK::AMarbleRaceHUDY2* HUD);
	std::string ResolveTrackRecordSummary(SDK::AMarbleRaceGameState* GameState, SDK::AMarbleRaceHUDY2* HUD);
	SDK::AMarble* FindMarbleByNameSafe(SDK::AMarbleRaceGameMode* GameMode, const std::string& utf8Name);
	void PopulateRacerActorData(
		SDK::AMarble* Marble,
		const SDK::FVector& finishPos,
		bool bHasFinishPos,
		LiveRacerInfo& outInfo,
		SDK::FVector& outActorPos);

	void ResetSurvivalGraceCache();
	void ResetCachedWinnerSnapshot();
	void ResetTrackPlacementCache();
	bool GetMarbleTrackOffCourseMetrics(
		SDK::AMarble* marble,
		float& outPerpDistMeters,
		float& outBelowTrackMeters,
		float& outBelowRouteMinZMeters);
}
