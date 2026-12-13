#pragma once
#include <string>
#include <chrono>
#include <queue>
#include <mutex>
#include <atomic>
#include <vector>
#include <json/json.hpp>

// State Machine
enum ENeuroState
{
	STAGE_Welcome_Continue = 0,
	STAGE_Gamemode_Select,
	STAGE_Race_Map_Select,
	STAGE_Race_Lobby_Start,
	STAGE_Race_Game_Joining,
	STAGE_Race_Game_Waiting,
	STAGE_Race_Game_Started,
	STAGE_Race_Game_Finished,
	STAGE_Race_Game_At_Results
};

// Global variable declarations
extern std::atomic<bool> bBotActive;
extern std::atomic<bool> bInspectWidgetsRequested;
extern std::wstring ActiveMatchID;
extern std::string GameName;

inline std::mutex& GetGlobalCooldownsMutex()
{
	static std::mutex mtx;
	return mtx;
}

inline nlohmann::json& GetGlobalCooldowns()
{
	static nlohmann::json instance = nlohmann::json::object();
	return instance;
}

inline long long GetCurrentTimeMs()
{
	return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}

// FORWARD DECLARATION
namespace SDK
{
	class AMarble;
}

struct PendingAction
{
	std::string ActionName;
	std::string RawData;
	std::string ResponseId;
	bool HasNeuroResponse = false;
};

// Holds our current state so the WebSocket thread, MainThread, and UE GameThread can coordinate safely
class MarblesGameState
{
public:
	std::atomic<ENeuroState> CurrentState{ STAGE_Welcome_Continue };
	std::atomic<bool> bReregisterAllRequested{ false };
	std::atomic<bool> bIsLoadingScreen{ false };
	bool successfulLastAction = false;

	// Only accessed on the GameThread
	bool IsGravityModified = false;
	float OriginalGravityZ = -980.0f; // Default Unreal gravity
	std::chrono::time_point<std::chrono::steady_clock> GravityResetTime;

	// Mass action (GameThread only)
	struct ActiveMassModifier
	{
		SDK::AMarble* MarblePtr;
		float OriginalMass;
		std::chrono::time_point<std::chrono::steady_clock> ResetTime;
	};
	std::vector<ActiveMassModifier> ActiveMassModifiers;

	// Size action (GameThread only)
	struct ActiveSizeModifier
	{
		SDK::AMarble* MarblePtr;
		float OriginalScale;
		std::chrono::time_point<std::chrono::steady_clock> ResetTime;
	};
	std::vector<ActiveSizeModifier> ActiveSizeModifiers;

	std::string ActiveCharacterId;
	std::string ActiveCharacterName;

	void PushPendingAction(PendingAction action)
	{
		std::lock_guard<std::mutex> lock(pendingActionsMutex);
		pendingActions.push(std::move(action));
	}

	bool TryPopPendingAction(PendingAction& outAction)
	{
		std::lock_guard<std::mutex> lock(pendingActionsMutex);
		if (pendingActions.empty())
			return false;
		outAction = std::move(pendingActions.front());
		pendingActions.pop();
		return true;
	}

	bool HasPendingActions()
	{
		std::lock_guard<std::mutex> lock(pendingActionsMutex);
		return !pendingActions.empty();
	}

	void ClearPendingActions()
	{
		std::lock_guard<std::mutex> lock(pendingActionsMutex);
		while (!pendingActions.empty())
			pendingActions.pop();
	}

private:
	std::mutex pendingActionsMutex;
	std::queue<PendingAction> pendingActions;
};


struct TwitchOverride
{
	std::string CommandType; // "STATE", "BUTTON", "ACTION"
	std::string Payload;     // sanitized state/button/action name
	std::string RawData;     // optional validated JSON payload for ACTION overrides
};

extern std::queue<TwitchOverride> OverrideQueue;
extern std::mutex OverrideMutex;

void PushOverride(const std::string& type, const std::string& payload, const std::string& rawData = "");

