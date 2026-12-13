#include "Neuro/NeuroClient.h"
#include "Core/Common.h"
#include "Audio/RadioPlayer.h"
#include "Gamemodes/Menu/Menu.h"
#include "Gamemodes/GameModes.h"
#include "Gamemodes/Race/Race.h"
#include <cctype>

// Ctor implementation
NeuroMarbles::NeuroMarbles(const std::string& uri, const std::string& game_name, MarblesGameState& gameState,
	std::ostream* output_stream, std::ostream* error_stream)
	: NeuroGameClient(uri, game_name, output_stream, error_stream), state(gameState)
{}

bool NeuroMarbles::isWaitingForForcedAction() const
{
	return waitingForForcedAction; // Grabs the protected variable from the SDK
}

void NeuroMarbles::handleMessage(const NeuroIXWebsocket::NeuroResponse& response)
{
	// Intercept startup acknowledgement
	if (response.getCommand() == "startup")
	{
		state.ActiveCharacterId = response.getCharacterId();
		state.ActiveCharacterName = response.getDisplayName();
		std::cout << "Neuro connected! Character: " << response.getDisplayName() << " (Session: " << response.getSessionId() << ")" << std::endl;
		return;
	}

	if (response.getCommand() == "actions/reregister_all")
	{
		std::cout << "[Neuro] Received actions/reregister_all; scheduling action re-registration on GameThread." << std::endl;
		state.bReregisterAllRequested.store(true, std::memory_order_release);
		return;
	}

	if (response.getCommand() != "action")
	{
		std::cout << "Not an action!" << std::endl;
		return;
	}

	std::string actionName;
	try
	{
		actionName = response.getName();
	}
	catch (const std::exception& e)
	{
		std::string resp = std::string("JSON validation failed: ") + e.what();
		std::cout << resp << std::endl;
		sendActionResult(response, false, resp);
		return;
	}

	if (!bBotActive.load(std::memory_order_acquire))
	{
		sendActionResult(response, false, "The integration is currently paused.");
		return;
	}

	if (state.bIsLoadingScreen.load(std::memory_order_acquire))
	{
		sendActionResult(response, false, "The game is currently on a loading screen. Please wait a few seconds.");
		return;
	}

	const std::string raw_data = response.getData();
	const ENeuroState currentState = state.CurrentState.load(std::memory_order_acquire);

	auto parseObjectData = [&raw_data](nlohmann::json& outJson) -> bool
	{
		if (raw_data.empty() || raw_data == "undefined" || raw_data == "null")
		{
			outJson = nlohmann::json::object();
			return true;
		}
		try
		{
			outJson = nlohmann::json::parse(raw_data);
			if (outJson.is_string())
			{
				outJson = nlohmann::json::parse(outJson.get<std::string>());
			}
			return outJson.is_object();
		}
		catch (...)
		{
			return false;
		}
	};

	auto equalsIgnoreCase = [](const std::string& a, const std::string& b) -> bool
	{
		if (a.size() != b.size())
			return false;
		for (size_t i = 0; i < a.size(); ++i)
		{
			if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i])))
				return false;
		}
		return true;
	};

	auto remainingCooldownSeconds = [](long long cooldownExpiry, long long currentTime) -> long long
	{
		long long diff = cooldownExpiry - currentTime;
		return diff > 0 ? ((diff + 999) / 1000) : 1;
	};

	std::string resp;
	bool bQueueAction = false;

	if (actionName == "click_welcome_continue" && currentState == STAGE_Welcome_Continue)
	{
		bQueueAction = true;
	}
	else if (actionName == "menu_go_back" && (currentState == STAGE_Race_Map_Select || currentState == STAGE_Race_Lobby_Start))
	{
		bQueueAction = true;
	}
	else if (actionName == "select_race_mode" && currentState == STAGE_Gamemode_Select)
	{
		bQueueAction = true;
	}
	else if (actionName == "randomize_race_map" && currentState == STAGE_Race_Map_Select)
	{
		bQueueAction = true;
	}
	else if (actionName == "switch_race_category" && currentState == STAGE_Race_Map_Select)
	{
		nlohmann::json parsedData;
		if (parseObjectData(parsedData) && parsedData.contains("category") && parsedData["category"].is_string())
		{
			const std::string requestedCategory = parsedData["category"].get<std::string>();
			if (equalsIgnoreCase(requestedCategory, "standard") ||
				equalsIgnoreCase(requestedCategory, "laps") ||
				equalsIgnoreCase(requestedCategory, "lap") ||
				equalsIgnoreCase(requestedCategory, "community"))
			{
				bQueueAction = true;
			}
			else
			{
				resp = "Invalid 'category'. Must be 'standard', 'laps', or 'community'.";
			}
		}
		else
		{
			resp = "The data format is incorrect. Please provide string 'category' ('standard', 'laps', or 'community').";
		}
	}
	else if (actionName == "search_community_maps" && currentState == STAGE_Race_Map_Select)
	{
		nlohmann::json parsedData;
		if (parseObjectData(parsedData) && parsedData.contains("query") && parsedData["query"].is_string())
		{
			const std::string query = parsedData["query"].get<std::string>();
			if (query.size() <= 128)
			{
				bQueueAction = true;
			}
			else
			{
				resp = "Search query is too long (maximum 128 characters).";
			}
		}
		else
		{
			resp = "The data format is incorrect. Please provide a string 'query'.";
		}
	}
	else if (actionName == "select_community_map" && currentState == STAGE_Race_Map_Select)
	{
		nlohmann::json parsedData;
		if (parseObjectData(parsedData) && parsedData.contains("map_name") && parsedData["map_name"].is_string())
		{
			const std::string mapName = parsedData["map_name"].get<std::string>();
			if (!mapName.empty())
			{
				bQueueAction = true;
			}
			else
			{
				resp = "Map name cannot be empty.";
			}
		}
		else
		{
			resp = "The data format is incorrect. Please provide a non-empty string 'map_name'.";
		}
	}
	else if (actionName == "select_community_map_index" && currentState == STAGE_Race_Map_Select)
	{
		nlohmann::json parsedData;
		if (parseObjectData(parsedData) && parsedData.contains("index") && parsedData["index"].is_number_integer())
		{
			const int requestedIndex = parsedData["index"].get<int>();
			if (requestedIndex >= 1)
			{
				bQueueAction = true;
			}
			else
			{
				resp = "The map index must be 1 or greater.";
			}
		}
		else
		{
			resp = "The data format is incorrect. Please provide an integer 'index'.";
		}
	}
	else if (actionName == "race_start_lobby" && currentState == STAGE_Race_Lobby_Start)
	{
		bQueueAction = true;
	}
	else if (actionName == "race_join_game" && currentState == STAGE_Race_Game_Joining)
	{
		// IsRaceJoinable() touches UE GObjects and is therefore evaluated safely on the GameThread
		bQueueAction = true;
	}
	else if (actionName == "race_start_game" && currentState == STAGE_Race_Game_Waiting)
	{
		bQueueAction = true;
	}
	else if (actionName == "get_joined_players" && currentState == STAGE_Race_Game_Waiting)
	{
		nlohmann::json parsedData;
		if (parseObjectData(parsedData) && parsedData.contains("amount") && parsedData["amount"].is_number_integer())
		{
			int requestedAmount = parsedData["amount"].get<int>();
			if (requestedAmount >= 1 && requestedAmount <= 1000)
			{
				bQueueAction = true;
			}
			else
			{
				resp = "The amount must be between 1 and 1000.";
			}
		}
		else
		{
			resp = "The data format is incorrect, please provide an integer 'amount'.";
		}
	}
	else if (actionName == "kick_player" && currentState == STAGE_Race_Game_Waiting)
	{
		nlohmann::json parsedData;
		if (parseObjectData(parsedData) && parsedData.contains("username") && parsedData["username"].is_string())
		{
			std::string requestedUsername = parsedData["username"].get<std::string>();
			auto isProtectedUser = [&](const std::string& username) -> bool
			{
				if (!state.ActiveCharacterName.empty() && equalsIgnoreCase(username, state.ActiveCharacterName))
					return true;

				std::string channelOwner = GetConfigString("TwitchChannelname", "");
				while (!channelOwner.empty() && channelOwner.front() == '#')
					channelOwner.erase(channelOwner.begin());
				if (!channelOwner.empty() && equalsIgnoreCase(username, channelOwner))
					return true;

				const std::vector<std::string> protectedUsers = GetConfigStringList("ProtectedUsers", "vedal987");
				for (const auto& entry : protectedUsers)
				{
					if (equalsIgnoreCase(username, entry))
						return true;
				}
				return false;
			};

			if (requestedUsername.empty())
			{
				resp = "Username cannot be empty.";
			}
			else if (isProtectedUser(requestedUsername))
			{
				resp = "You can't kick yourself or a protected player!";
			}
			else
			{
				std::lock_guard<std::mutex> cdLock(GetGlobalCooldownsMutex());
				long long currentTime = GetCurrentTimeMs();
				long long cooldownExpiry = GetGlobalCooldowns().contains("kick_cooldown")
					? GetGlobalCooldowns()["kick_cooldown"].get<long long>()
					: 0;

				if (currentTime < cooldownExpiry)
				{
					long long remainingSeconds = remainingCooldownSeconds(cooldownExpiry, currentTime);
					resp = "I can't do that right now! The kick command is on cooldown for another " + std::to_string(remainingSeconds) + " seconds.";
				}
				else
				{
					int cd = GetConfigInt("KickCooldown", 1);
					GetGlobalCooldowns()["kick_cooldown"] = currentTime + (static_cast<long long>(cd) * 1000);
					bQueueAction = true;
				}
			}
		}
		else
		{
			resp = "The data format is incorrect. Please provide a string 'username'.";
		}
	}
	else if ((actionName == "race_focus_first_place" ||
		actionName == "race_focus_second_place" ||
		actionName == "race_focus_third_place" ||
		actionName == "race_focus_random_player") &&
		currentState == STAGE_Race_Game_Started)
	{
		bQueueAction = true;
	}
	else if (actionName == "race_focus_player" && currentState == STAGE_Race_Game_Started)
	{
		nlohmann::json parsedData;
		if (parseObjectData(parsedData) &&
			parsedData.contains("username") && parsedData["username"].is_string())
		{
			const std::string requestedUsername = parsedData["username"].get<std::string>();
			const size_t firstNonWs = requestedUsername.find_first_not_of(" \t\r\n");
			if (firstNonWs == std::string::npos)
			{
				resp = "Username cannot be empty.";
			}
			else
			{
				bQueueAction = true;
			}
		}
		else
		{
			resp = "The data format is incorrect. Please provide a string 'username'.";
		}
	}
	else if (actionName == "set_global_gravity" && currentState == STAGE_Race_Game_Started)
	{
		nlohmann::json parsedData;
		if (parseObjectData(parsedData) &&
			parsedData.contains("amount") && parsedData["amount"].is_number() &&
			parsedData.contains("duration") && parsedData["duration"].is_number_integer())
		{
			double requestedAmount = parsedData["amount"].get<double>();
			int requestedDuration = parsedData["duration"].get<int>();

			if (std::isfinite(requestedAmount) && requestedAmount >= -5500.0 && requestedAmount <= 50.0 &&
				requestedDuration >= 1 && requestedDuration <= 5)
			{
				std::lock_guard<std::mutex> cdLock(GetGlobalCooldownsMutex());
				long long currentTime = GetCurrentTimeMs();
				long long cooldownExpiry = GetGlobalCooldowns().contains("gravity_cooldown")
					? GetGlobalCooldowns()["gravity_cooldown"].get<long long>()
					: 0;

				if (currentTime < cooldownExpiry)
				{
					long long remainingSeconds = remainingCooldownSeconds(cooldownExpiry, currentTime);
					resp = "I can't do that right now! The gravity command is on cooldown for another " + std::to_string(remainingSeconds) + " seconds.";
				}
				else
				{
					int cd = GetConfigInt("GravityCooldown", 60);
					GetGlobalCooldowns()["gravity_cooldown"] = currentTime + (static_cast<long long>(requestedDuration) * 1000) + (static_cast<long long>(cd) * 1000);
					bQueueAction = true;
				}
			}
			else
			{
				resp = "Gravity amount must be between -5500 and 50, and duration must be between 1 and 5 seconds.";
			}
		}
		else
		{
			resp = "The data format is incorrect, please provide numeric 'amount' and integer 'duration'.";
		}
	}
	else if (actionName == "set_marble_mass" && currentState == STAGE_Race_Game_Started)
	{
		nlohmann::json parsedData;
		if (parseObjectData(parsedData) &&
			parsedData.contains("username") && parsedData["username"].is_string() &&
			parsedData.contains("amount") && parsedData["amount"].is_number())
		{
			std::string requestedUsername = parsedData["username"].get<std::string>();
			double requestedAmount = parsedData["amount"].get<double>();

			if (requestedUsername.empty())
			{
				resp = "Username cannot be empty.";
			}
			else if (!std::isfinite(requestedAmount) || requestedAmount < 1.0 || requestedAmount > 80.0)
			{
				resp = "Marble mass must be between 1 and 80.";
			}
			else
			{
				std::lock_guard<std::mutex> cdLock(GetGlobalCooldownsMutex());
				long long currentTime = GetCurrentTimeMs();
				long long cooldownExpiry = GetGlobalCooldowns().contains("mass_cooldown")
					? GetGlobalCooldowns()["mass_cooldown"].get<long long>()
					: 0;

				if (currentTime < cooldownExpiry)
				{
					long long remainingSeconds = remainingCooldownSeconds(cooldownExpiry, currentTime);
					resp = "I can't do that right now! The mass command is on cooldown for another " + std::to_string(remainingSeconds) + " seconds.";
				}
				else
				{
					int cd = GetConfigInt("MassCooldown", 15);
					GetGlobalCooldowns()["mass_cooldown"] = currentTime + (static_cast<long long>(cd) * 1000);
					bQueueAction = true;
				}
			}
		}
		else
		{
			resp = "The data format is incorrect. Please provide a string 'username' and numeric 'amount'.";
		}
	}
	else if (actionName == "set_marble_size" && currentState == STAGE_Race_Game_Started)
	{
		nlohmann::json parsedData;
		if (parseObjectData(parsedData) &&
			parsedData.contains("username") && parsedData["username"].is_string() &&
			parsedData.contains("amount") && parsedData["amount"].is_number())
		{
			std::string requestedUsername = parsedData["username"].get<std::string>();
			double requestedAmount = parsedData["amount"].get<double>();

			if (requestedUsername.empty())
			{
				resp = "Username cannot be empty.";
			}
			else if (std::isfinite(requestedAmount) && requestedAmount >= 0.1 && requestedAmount <= 5.0)
			{
				std::lock_guard<std::mutex> cdLock(GetGlobalCooldownsMutex());
				long long currentTime = GetCurrentTimeMs();
				long long cooldownExpiry = GetGlobalCooldowns().contains("size_cooldown")
					? GetGlobalCooldowns()["size_cooldown"].get<long long>()
					: 0;

				if (currentTime < cooldownExpiry)
				{
					long long remainingSeconds = remainingCooldownSeconds(cooldownExpiry, currentTime);
					resp = "Size command is on cooldown for another " + std::to_string(remainingSeconds) + " seconds.";
				}
				else
				{
					int cd = GetConfigInt("SizeCooldown", 15);
					GetGlobalCooldowns()["size_cooldown"] = currentTime + (static_cast<long long>(cd) * 1000);
					bQueueAction = true;
				}
			}
			else
			{
				resp = "Marble size multiplier must be between 0.1 and 5.0.";
			}
		}
		else
		{
			resp = "The data format is incorrect. Please provide a string 'username' and numeric 'amount'.";
		}
	}
	else if (actionName == "set_camera_distance" && currentState == STAGE_Race_Game_Started)
	{
		nlohmann::json parsedData;
		if (parseObjectData(parsedData) && parsedData.contains("distance") && parsedData["distance"].is_number())
		{
			const double requestedDistance = parsedData["distance"].get<double>();
			if (std::isfinite(requestedDistance) && requestedDistance >= 150.0 && requestedDistance <= 6000.0)
			{
				std::lock_guard<std::mutex> cdLock(GetGlobalCooldownsMutex());
				const long long currentTime = GetCurrentTimeMs();
				const long long cooldownExpiry = GetGlobalCooldowns().contains("camera_distance_cooldown")
					? GetGlobalCooldowns()["camera_distance_cooldown"].get<long long>()
					: 0;

				int cd = GetConfigInt("CameraDistanceCooldown", 0);
				if (cd < 0)
					cd = 0;

				if (cd > 0 && currentTime < cooldownExpiry)
				{
					const long long remainingSeconds = remainingCooldownSeconds(cooldownExpiry, currentTime);
					resp = "I can't do that right now! The camera distance command is on cooldown for another " +
						std::to_string(remainingSeconds) + " seconds.";
				}
				else
				{
					if (cd > 0)
					{
						GetGlobalCooldowns()["camera_distance_cooldown"] = currentTime + (static_cast<long long>(cd) * 1000);
					}
					bQueueAction = true;
				}
			}
			else
			{
				resp = "Camera distance must be between 150 and 6000.";
			}
		}
		else
		{
			resp = "The data format is incorrect. Please provide numeric 'distance'.";
		}
	}
	else if ((actionName == "result_exit_race_menu" || actionName == "result_next_random_map") && currentState == STAGE_Race_Game_At_Results)
	{
		bQueueAction = true;
	}
	else if (actionName == "set_radio_station" &&
		(currentState == STAGE_Gamemode_Select ||
		 currentState == STAGE_Race_Map_Select ||
		 currentState == STAGE_Race_Lobby_Start ||
		 currentState == STAGE_Race_Game_Joining ||
		 currentState == STAGE_Race_Game_Waiting ||
		 currentState == STAGE_Race_Game_Started ||
		 currentState == STAGE_Race_Game_At_Results))
	{
		if (!Audio_Radio::IsRadioFeatureEnabled())
		{
			resp = "Online radio is disabled or has no configured stations.";
		}
		else
		{
			nlohmann::json parsedData;
			if (parseObjectData(parsedData) && parsedData.contains("station") && parsedData["station"].is_string())
			{
				const std::string requestedStation = parsedData["station"].get<std::string>();
				std::string canonicalStation;
				if (!Audio_Radio::IsValidStationChoice(requestedStation, canonicalStation))
				{
					const std::vector<std::string> choices = Audio_Radio::GetStationActionChoices();
					std::string validList;
					for (size_t i = 0; i < choices.size(); ++i)
					{
						if (i > 0)
							validList += ", ";
						validList += choices[i];
					}
					resp = "Invalid 'station'. Valid options: " + validList + ".";
				}
				else
				{
					std::lock_guard<std::mutex> cdLock(GetGlobalCooldownsMutex());
					const long long currentTime = GetCurrentTimeMs();
					const long long cooldownExpiry = GetGlobalCooldowns().contains("radio_cooldown")
						? GetGlobalCooldowns()["radio_cooldown"].get<long long>()
						: 0;

					int cd = GetConfigInt("RadioCooldown", 15);
					if (cd < 0)
						cd = 0;

					if (cd > 0 && currentTime < cooldownExpiry)
					{
						const long long remainingSeconds = remainingCooldownSeconds(cooldownExpiry, currentTime);
						resp = "I can't do that right now! The radio command is on cooldown for another " +
							std::to_string(remainingSeconds) + " seconds.";
					}
					else
					{
						if (cd > 0)
						{
							GetGlobalCooldowns()["radio_cooldown"] = currentTime + (static_cast<long long>(cd) * 1000);
						}
						bQueueAction = true;
					}
				}
			}
			else
			{
				resp = "The data format is incorrect. Please provide string 'station'.";
			}
		}
	}
	else
	{
		resp = "That's not a valid move for this state!";
	}

	if (bQueueAction)
	{
		state.PushPendingAction(PendingAction{ actionName, raw_data, response.getId(), true });
	}
	else
	{
		sendActionResult(response, false, resp.empty() ? "Invalid action or parameters." : resp);
	}
}