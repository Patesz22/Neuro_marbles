#include "Neuro/ComplexActions.h"
#include "Core/Config.h"
#include "Audio/RadioPlayer.h"

namespace Audio_Radio
{
	NeuroIXWebsocket::Action* actSetRadioStation = nullptr;
}

namespace Mode_Race
{
	NeuroIXWebsocket::Action* actSwitchRaceCategory = nullptr;
	NeuroIXWebsocket::Action* actSearchCommunityMaps = nullptr;
	NeuroIXWebsocket::Action* actSelectCommunityMap = nullptr;
	NeuroIXWebsocket::Action* actSelectCommunityMapIndex = nullptr;
	NeuroIXWebsocket::Action* actRaceGetJoinedPlayers = nullptr;
	NeuroIXWebsocket::Action* actSetGlobalGravity = nullptr;
	NeuroIXWebsocket::Action* actSetMarbleMass = nullptr;
	NeuroIXWebsocket::Action* actKickPlayer = nullptr;
	NeuroIXWebsocket::Action* actSetMarbleSize = nullptr;
	NeuroIXWebsocket::Action* actSetCameraDistance = nullptr;
	NeuroIXWebsocket::Action* actRaceFocusPlayer = nullptr;

	void InitComplexActions()
	{
		if (!actSwitchRaceCategory)
		{
			actSwitchRaceCategory = new NeuroIXWebsocket::Action(
				"switch_race_category",
				"Switch the race track category tab between 'standard', 'laps', and 'community'.",
				nlohmann::json::parse(R"(
                    {
                        "type": "object",
                        "properties": {
                            "category": {
                                "type": "string",
                                "description": "The race track category to switch to: 'standard', 'laps', or 'community'.",
                                "enum": ["standard", "laps", "community"]
                            }
                        },
                        "required": ["category"]
                    }
                )")
			);
		}

		if (!actSearchCommunityMaps)
		{
			actSearchCommunityMaps = new NeuroIXWebsocket::Action(
				"search_community_maps",
				"Search or filter player-made community maps in the Community tab! Matches loaded map names/creators locally or searches creators online. Pass an empty string to reset to Latest maps. Use the random race action to select between results.",
				nlohmann::json::parse(R"(
                    {
                        "type": "object",
                        "properties": {
                            "query": {
                                "type": "string",
                                "description": "Community map name keyword (filters loaded maps) or creator username to search (empty string resets to Latest maps)."
                            }
                        },
                        "required": ["query"]
                    }
                )")
			);
		}

		if (!actSelectCommunityMap)
		{
			actSelectCommunityMap = new NeuroIXWebsocket::Action(
				"select_community_map",
				"Select a specific community map from the currently loaded Community map list by name.",
				nlohmann::json::parse(R"(
                    {
                        "type": "object",
                        "properties": {
                            "map_name": {
                                "type": "string",
                                "description": "The name (or partial name) of the community map to select from the current list."
                            }
                        },
                        "required": ["map_name"]
                    }
                )")
			);
		}

		if (!actSelectCommunityMapIndex)
		{
			actSelectCommunityMapIndex = new NeuroIXWebsocket::Action(
				"select_community_map_index",
				"Select and click a community map from the search results by its 1-based index (only available when there are fewer than 20 results).",
				nlohmann::json::parse(R"(
                    {
                        "type": "object",
                        "properties": {
                            "index": {
                                "type": "integer",
                                "description": "The 1-based index of the community map from the search results list to click (1 to 19).",
                                "minimum": 1,
                                "maximum": 19
                            }
                        },
                        "required": ["index"]
                    }
                )")
			);
		}

		if (!actRaceGetJoinedPlayers)
		{
			actRaceGetJoinedPlayers = new NeuroIXWebsocket::Action(
				"get_joined_players",
				"Returns the specified amount of currently joined players. Input range is 1-1000, single integer.",
				nlohmann::json::parse(R"(
                    {
                        "type": "object",
                        "properties": {
                            "amount": {
                                "type": "integer",
                                "description": "The number of players to fetch. Input range is 1-1000.",
                                "minimum": 1,
                                "maximum": 1000
                            }
                        },
                        "required": ["amount"]
                    }
                )")
			);
		}

		if (!actSetGlobalGravity)
		{
			const int gravityCooldown = GetConfigInt("GravityCooldown", 60);
			const std::string gravityDesc =
				"Changes the global race gravity for the specified duration. Default gravity is -3920. Use positive numbers to make marbles float up! Minimum is -5500, maximum is 50. Duration is between 1-5 sec. The cooldown is " +
				std::to_string(gravityCooldown) + "s.";

			actSetGlobalGravity = new NeuroIXWebsocket::Action(
				"set_global_gravity",
				gravityDesc,
				nlohmann::json::parse(R"(
                    {
                        "type": "object",
                        "properties": {
                            "amount": {
                                "type": "number",
                                "description": "The new gravity value. Default gravity is -3920. Use positive numbers to make marbles float up! Minimum is -5500, maximum is 50.",
                                "minimum": -5500,
                                "maximum": 50
                            },
                            "duration": {
                                "type": "integer",
                                "description": "How long the gravity change lasts in seconds.",
                                "minimum": 1,
                                "maximum": 5
                            }
                        },
                        "required": ["amount", "duration"]
                    }
                )")
			);
		}

		if (!actSetMarbleMass)
		{
			actSetMarbleMass = new NeuroIXWebsocket::Action(
				"set_marble_mass",
				"Changes the weight of a specific viewer's marble. The mass 37.88 is default. >37.88 is heavy, <37.88 is light.",
				nlohmann::json::parse(R"(
                {
                    "type": "object",
                    "properties": {
                        "username": {
                            "type": "string",
                            "description": "The exact Twitch username of the player."
                        },
                        "amount": {
                            "type": "number",
                            "description": "The new mass. 37.88 is default. >37.88 is heavy, <37.88 is light.",
                            "minimum": 1,
                            "maximum": 80.0
                        }
                    },
                    "required": ["username", "amount"]
                }
                )")
			);
		}

		if (!actKickPlayer)
		{
			actKickPlayer = new NeuroIXWebsocket::Action(
				"kick_player",
				"Kicks a specific viewer from the current race.",
				nlohmann::json::parse(R"(
                {
                    "type": "object",
                    "properties": {
                        "username": {
                            "type": "string",
                            "description": "The exact Twitch username of the player to kick."
                        }
                    },
                    "required": ["username"]
                }
                )")
			);
		}

		if (!actSetMarbleSize)
		{
			actSetMarbleSize = new NeuroIXWebsocket::Action(
				"set_marble_size",
				"Changes the physical size of a specific viewer's marble. The multiplier: 1.0 is normal. 2.0 is double size, 0.5 is half size.",
				nlohmann::json::parse(R"(
                {
                    "type": "object",
                    "properties": {
                        "username": {
                            "type": "string",
                            "description": "The exact Twitch username of the player."
                        },
                        "amount": {
                            "type": "number",
                            "description": "The new size multiplier. 1.0 is normal. 2.0 is double size, 0.5 is half size.",
                            "minimum": 0.1,
                            "maximum": 5.0
                        }
                    },
                    "required": ["username", "amount"]
                }
                )")
			);
		}

		if (!actSetCameraDistance)
		{
			int cameraCooldown = GetConfigInt("CameraDistanceCooldown", 0);
			if (cameraCooldown < 0)
				cameraCooldown = 0;

			std::string cameraDesc =
				"Changes the camera distance from the marble (and free camera) in Unreal units. Default focus distance is 1500. Smaller values zoom closer (200-500 for close-up), larger values zoom out (3000-6000 for wide view). Range: 150 to 6000.";
			if (cameraCooldown > 0)
			{
				cameraDesc += " Cooldown: " + std::to_string(cameraCooldown) + "s.";
			}

			actSetCameraDistance = new NeuroIXWebsocket::Action(
				"set_camera_distance",
				cameraDesc,
				nlohmann::json::parse(R"(
                {
                    "type": "object",
                    "properties": {
                        "distance": {
                            "type": "number",
                            "description": "Camera distance in Unreal units (150 = very close-up, 1500 = default marble follow distance, 4500 = wide overhead view).",
                            "minimum": 150,
                            "maximum": 6000
                        }
                    },
                    "required": ["distance"]
                }
                )")
			);
		}

		if (!actRaceFocusPlayer)
		{
			actRaceFocusPlayer = new NeuroIXWebsocket::Action(
				"race_focus_player",
				"Focus a specific player's marble in view by their username if they are found in the race.",
				nlohmann::json::parse(R"(
                {
                    "type": "object",
                    "properties": {
                        "username": {
                            "type": "string",
                            "description": "The Twitch username or display name of the player to focus."
                        }
                    },
                    "required": ["username"]
                }
                )")
			);
		}

		Audio_Radio::Initialize();
		if (!Audio_Radio::actSetRadioStation && Audio_Radio::IsRadioFeatureEnabled())
		{
			const std::vector<std::string> choices = Audio_Radio::GetStationActionChoices();
			std::string choicesSummary;
			for (size_t i = 0; i < choices.size(); ++i)
			{
				if (i > 0)
					choicesSummary += ", ";
				choicesSummary += "'" + choices[i] + "'";
			}

			int radioCooldown = GetConfigInt("RadioCooldown", 15);
			if (radioCooldown < 0)
				radioCooldown = 0;

			std::string radioDesc =
				"Switch the background music to a configured online radio station or 'game_music' to restore the game's soundtrack. Options: " +
				choicesSummary + ".";
			if (radioCooldown > 0)
			{
				radioDesc += " Cooldown: " + std::to_string(radioCooldown) + "s.";
			}

			nlohmann::json radioSchema = {
				{ "type", "object" },
				{ "properties", {
					{ "station", {
						{ "type", "string" },
						{ "description", "Radio station preset name to stream, or 'game_music' to restore the in-game soundtrack." },
						{ "enum", choices }
					}}
				}},
				{ "required", nlohmann::json::array({ "station" }) }
			};

			Audio_Radio::actSetRadioStation = new NeuroIXWebsocket::Action(
				"set_radio_station",
				radioDesc,
				radioSchema
			);
		}
	}

	void FreeComplexActions()
	{
		if (actSwitchRaceCategory)
		{
			delete actSwitchRaceCategory;
			actSwitchRaceCategory = nullptr;
		}

		if (actSearchCommunityMaps)
		{
			delete actSearchCommunityMaps;
			actSearchCommunityMaps = nullptr;
		}

		if (actSelectCommunityMap)
		{
			delete actSelectCommunityMap;
			actSelectCommunityMap = nullptr;
		}

		if (actSelectCommunityMapIndex)
		{
			delete actSelectCommunityMapIndex;
			actSelectCommunityMapIndex = nullptr;
		}

		if (actRaceGetJoinedPlayers)
		{
			delete actRaceGetJoinedPlayers;
			actRaceGetJoinedPlayers = nullptr;
		}

		if (actSetGlobalGravity)
		{
			delete actSetGlobalGravity;
			actSetGlobalGravity = nullptr;
		}

		if (actSetMarbleMass)
		{
			delete actSetMarbleMass;
			actSetMarbleMass = nullptr;
		}

		if (actKickPlayer)
		{
			delete actKickPlayer;
			actKickPlayer = nullptr;
		}

		if (actSetMarbleSize)
		{
			delete actSetMarbleSize;
			actSetMarbleSize = nullptr;
		}

		if (actSetCameraDistance)
		{
			delete actSetCameraDistance;
			actSetCameraDistance = nullptr;
		}

		if (actRaceFocusPlayer)
		{
			delete actRaceFocusPlayer;
			actRaceFocusPlayer = nullptr;
		}

		if (Audio_Radio::actSetRadioStation)
		{
			delete Audio_Radio::actSetRadioStation;
			Audio_Radio::actSetRadioStation = nullptr;
		}
	}
};
