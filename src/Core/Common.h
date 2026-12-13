#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#ifndef _CRT_SECURE_NO_WARNINGS
#define _CRT_SECURE_NO_WARNINGS
#endif

#include <winsock2.h>
#include <windows.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <iostream>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "json/json.hpp"
#include "SDK.hpp"

#include "Core/Logging.h"
#include "Core/Config.h"
#include "Core/GameState.h"
#include "Core/Utils.h"
#include "Core/GameThreadHook.h"
#include "Core/DynamicMemory.h"

#include "Dependencies/NeuroGameSDKIXWebsocket.hpp"
#include "Neuro/NeuroClient.h"
#include "Neuro/ComplexActions.h"
#include "Gamemodes/Race/Race.h"
