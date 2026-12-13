#pragma once
#include <string>
#include <vector>
#include <chrono>

class NeuroMarbles;
class MarblesGameState;
struct PendingAction;

namespace Audio_Radio
{
	struct RadioStation
	{
		std::string Name;
		std::string Url;
	};

	void Initialize();
	void BeginShutdown();
	bool NeedsGameMusicRestore();
	void RestoreGameMusicOnGameThread();
	void Shutdown();

	bool IsRadioFeatureEnabled();
	const std::vector<RadioStation>& GetConfiguredStations();
	std::vector<std::string> GetStationActionChoices();

	bool IsRadioPlaying();
	std::string GetActiveStationName();
	std::string GetActiveStationUrl();

	bool IsValidStationChoice(const std::string& stationName, std::string& outCanonicalName);

	void HandleAction(NeuroMarbles& client, MarblesGameState& state, const PendingAction& action);
	void Tick(NeuroMarbles& client, MarblesGameState& state);
	void CancelPendingSwitch(NeuroMarbles& client, const std::string& reason);
}
