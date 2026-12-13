#pragma once
#include <json/json.hpp>
#include "Dependencies/NeuroGameSDKIXWebsocket.hpp"

namespace Mode_Race
{
	extern NeuroIXWebsocket::Action* actSwitchRaceCategory;
	extern NeuroIXWebsocket::Action* actSearchCommunityMaps;
	extern NeuroIXWebsocket::Action* actSelectCommunityMap;
	extern NeuroIXWebsocket::Action* actSelectCommunityMapIndex;
	extern NeuroIXWebsocket::Action* actRaceGetJoinedPlayers;
	extern NeuroIXWebsocket::Action* actSetGlobalGravity;
	extern NeuroIXWebsocket::Action* actSetMarbleMass;
	extern NeuroIXWebsocket::Action* actKickPlayer;
	extern NeuroIXWebsocket::Action* actSetMarbleSize;
	extern NeuroIXWebsocket::Action* actSetCameraDistance;

	void InitComplexActions();

	void FreeComplexActions();
};

namespace Audio_Radio
{
	extern NeuroIXWebsocket::Action* actSetRadioStation;
}
