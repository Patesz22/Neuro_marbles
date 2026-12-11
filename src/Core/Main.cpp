#include "Core/Common.h"
#include "Audio/RadioPlayer.h"
#include "UI/LoadingScreenManager.h"
#include "Gamemodes/GameModes.h"
#include "Integrations/TwitchChat.h"

// Globals
std::atomic<bool> bBotActive{ false };
std::atomic<bool> bInspectWidgetsRequested{ false };
std::wstring ActiveMatchID = L"";
std::string GameName = "Marbles on Stream";
ENeuroState lastState = static_cast<ENeuroState>(-1);

bool IsMenuState(ENeuroState state)
{
	return state == STAGE_Welcome_Continue || state == STAGE_Gamemode_Select;
}

bool IsRaceState(ENeuroState state)
{

	return state >= STAGE_Race_Map_Select && state <= STAGE_Race_Game_At_Results;
}
bool IsRoyaleState(ENeuroState state)
{
	return false; // Implement 
}

DWORD WINAPI MainThread(LPVOID lpReserved)
{
	Sleep(5000);
	AllocConsole();
	FILE* fDummy = nullptr;
	freopen_s(&fDummy, "CONOUT$", "w", stdout);

	LoadConfig();
	Logger::Init();
	Audio_Radio::Initialize();
	UI_LoadingScreen::Initialize();

	Logger::Printf("==========================================\n");
	Logger::Printf("     MARBLES ON STREAM - NEURO INTEGRATION\n");
	Logger::Printf("==========================================\n");

	const bool bWidgetInspectorEnabled = (GetConfigInt("DebugWidgetInspector", 0) != 0);
	bBotActive.store(!bWidgetInspectorEnabled, std::memory_order_release);

	if (bWidgetInspectorEnabled)
	{
		Logger::Printf("\n\nWidget Inspector ENABLED. Bot starts PAUSED; press NUM1 to activate / deactivate the Neuro integration.\n\n");
	}
	else
	{
		Logger::Printf("\n\nNeuro Auto-Pilot: ENABLED automatically (press NUM1 anytime to pause / resume).\n\n");
	}

	std::cout << "Connecting to websocket..." << std::endl;
	Mode_Race::InitComplexActions();

	{
		MarblesGameState gameState{};
		NeuroMarbles client("ws://localhost:8000", GameName, gameState, &std::cout, &std::cerr);

		client.sendStartup();

		std::cout << "Websocket client initialized!" << std::endl;

		TwitchChatClient Twitch;
		std::string TwitchChannelName = GetConfigString("TwitchChannelname", "vedal987");
		Twitch.Start(TwitchChannelName);

		std::cout << "Twitch client started!" << std::endl;

		int searchTick = 0;
		bool bWasBotActiveInTick = false;
		auto lastIdleTickTime = std::chrono::steady_clock::now();
		auto lastHookRefreshTime = std::chrono::steady_clock::now();

		GameThreadHook::SetTickCallback([&]()
			{
				if (bInspectWidgetsRequested.exchange(false, std::memory_order_acq_rel) &&
					bWidgetInspectorEnabled &&
					!bBotActive.load(std::memory_order_acquire))
				{
					InspectUIWidgets();
				}

				const auto now = std::chrono::steady_clock::now();
				if (now - lastHookRefreshTime >= std::chrono::milliseconds(500))
				{
					lastHookRefreshTime = now;
					GameThreadHook::EnsureHooksInstalled();
				}

				UI_LoadingScreen::Tick();

				if (!bBotActive.load(std::memory_order_acquire))
				{
					bWasBotActiveInTick = false;
					gameState.bIsLoadingScreen.store(false, std::memory_order_release);
					Mode_Race::CancelPendingRandomize(client, "The integration is currently paused.");
					Mode_Race::CancelPendingExitToMenu(client, "The integration is currently paused.");
					Audio_Radio::CancelPendingSwitch(client, "The integration is currently paused.");
					PendingAction staleAction;
					while (gameState.TryPopPendingAction(staleAction))
					{
						if (staleAction.HasNeuroResponse)
						{
							client.sendActionResultById(staleAction.ResponseId, false, "The integration is currently paused.");
						}
					}
					return;
				}

				if (!bWasBotActiveInTick)
				{
					bWasBotActiveInTick = true;
					if (lastState != static_cast<ENeuroState>(-1))
					{
						gameState.bReregisterAllRequested.store(true, std::memory_order_release);
					}
				}

				if (gameState.bReregisterAllRequested.exchange(false, std::memory_order_acq_rel))
				{
					const ENeuroState activeState = gameState.CurrentState.load(std::memory_order_acquire);
					RegisterAnAction(EActionRegistry::Register, static_cast<ENeuroState>(-1), activeState, client);
					lastState = activeState;
				}

				// Checking for Twitch manual override on the UE GameThread
				while (true)
				{
					TwitchOverride currentCmd;
					bool hasCommand = false;

					{
						std::lock_guard<std::mutex> lock(OverrideMutex);
						if (!OverrideQueue.empty())
						{
							currentCmd = std::move(OverrideQueue.front());
							OverrideQueue.pop();
							hasCommand = true;
						}
					}

					if (!hasCommand)
						break;

					if (currentCmd.CommandType == "STATE")
					{
						try
						{
							// "!#override_state 5" forces STAGE_Race_Game_Waiting
							int newState = std::stoi(currentCmd.Payload);
							if (newState >= static_cast<int>(STAGE_Welcome_Continue) && newState <= static_cast<int>(STAGE_Race_Game_At_Results))
							{
								gameState.CurrentState.store(static_cast<ENeuroState>(newState), std::memory_order_release);
								Logger::Printf("[Twitch] Forced State Change to: %d\n", newState);
							}
							else
							{
								Logger::Printf("[Twitch] State ID out of range: %d\n", newState);
							}
						}
						catch (...)
						{
							Logger::Printf("[Twitch] Invalid state ID.\n");
						}
					}
					else if (currentCmd.CommandType == "BUTTON")
					{
						// "!#override_button StartButton"
						Mode_Race::PressInGameButton(currentCmd.Payload);
						Logger::Printf("[Twitch] Pressed Button: %s\n", currentCmd.Payload.c_str());
					}
					else if (currentCmd.CommandType == "ACTION")
					{
						// "!#override_action set_global_gravity {\"amount\":-100,\"duration\":3}"
						PendingAction forcedAction;
						forcedAction.ActionName = currentCmd.Payload;
						forcedAction.RawData = currentCmd.RawData;
						forcedAction.HasNeuroResponse = false;
						gameState.PushPendingAction(std::move(forcedAction));
						Logger::Printf("[Twitch] Forced Action: %s\n", currentCmd.Payload.c_str());
					}
				}

				// Drain all queued actions on the UE GameThread
				PendingAction action;
				while (gameState.TryPopPendingAction(action))
				{
					if (action.ActionName == "set_radio_station")
					{
						Audio_Radio::HandleAction(client, gameState, action);
						continue;
					}

					const ENeuroState currentState = gameState.CurrentState.load(std::memory_order_acquire);

					if (IsMenuState(currentState))
						Mode_Menu::ProcessAction(client, gameState, action);
					else if (IsRaceState(currentState))
						Mode_Race::ProcessAction(client, gameState, action);
					else if (IsRoyaleState(currentState))
						Mode_Royale::ProcessAction(client, gameState, action);
					else if (action.HasNeuroResponse)
						client.sendActionResultById(action.ResponseId, false, "No active gamemode handles this state.");
				}

				// Route Idle / Context gathering on ~10ms cadence
				if (now - lastIdleTickTime >= std::chrono::milliseconds(10))
				{
					lastIdleTickTime = now;
					const ENeuroState currentState = gameState.CurrentState.load(std::memory_order_acquire);

					if (searchTick % 3500 == 0)
					{
						Logger::Printf("[Neuro DEBUG] Waiting for Neuro at state: %d\n", static_cast<int>(currentState));
					}

					Audio_Radio::Tick(client, gameState);

					if (IsMenuState(currentState))
						Mode_Menu::ProcessIdle(client, gameState, searchTick);
					else if (IsRaceState(currentState))
						Mode_Race::ProcessIdle(client, gameState, searchTick);
					else if (IsRoyaleState(currentState))
						Mode_Royale::ProcessIdle(client, gameState, searchTick);

					searchTick++;
				}
			});

		GameThreadHook::EnsureHooksInstalled();

		bool bWasNumpad1Pressed = false;
		bool bWasLeftClicked = false;

		while (true)
		{
			// HARDWARE INPUTS
			if (bWidgetInspectorEnabled && !bBotActive.load(std::memory_order_acquire) && (GetAsyncKeyState(VK_LBUTTON) & 0x8000))
			{
				if (!bWasLeftClicked)
				{
					bWasLeftClicked = true;
					bInspectWidgetsRequested.store(true, std::memory_order_release);
				}
			}
			else
			{
				bWasLeftClicked = false;
			}

			if (GetAsyncKeyState(VK_NUMPAD1) & 0x8000)
			{
				if (!bWasNumpad1Pressed)
				{
					bWasNumpad1Pressed = true;
					const bool newActive = !bBotActive.load(std::memory_order_acquire);
					bBotActive.store(newActive, std::memory_order_release);
					Logger::Printf("\n>>> Neuro Auto-Pilot: %s <<<\n", newActive ? "ENABLED" : "DISABLED");
				}
			}
			else
			{
				bWasNumpad1Pressed = false;
			}

			if (GetAsyncKeyState(VK_END) & 1)
				break;

			// Watchdog: if GameThread hasn't ticked recently (e.g. level transition), ensure PC/HUD VTable hook is installed
			const long long lastTickMs = GameThreadHook::GetLastTickMs();
			const long long nowSteadyMs = std::chrono::duration_cast<std::chrono::milliseconds>(
				std::chrono::steady_clock::now().time_since_epoch()).count();
			if (lastTickMs == 0 || (nowSteadyMs - lastTickMs) > 1000)
			{
				GameThreadHook::EnsureHooksInstalled();
			}

			Sleep(10);
		}

		Logger::Printf("Ejecting...\n");

		bBotActive.store(false, std::memory_order_release);
		UI_LoadingScreen::BeginShutdown();
		Audio_Radio::BeginShutdown();
		for (int i = 0; i < 15 && Audio_Radio::NeedsGameMusicRestore(); ++i)
		{
			Sleep(10);
		}
		GameThreadHook::UninstallAllHooks();
		client.stop();
		Twitch.Stop();
	}

	UI_LoadingScreen::Shutdown();
	Audio_Radio::Shutdown();
	Mode_Race::FreeComplexActions();
	Logger::Shutdown();
	if (fDummy) fclose(fDummy);
	FreeConsole();
	FreeLibraryAndExitThread(static_cast<HMODULE>(lpReserved), 0);
	return TRUE;
}

BOOL WINAPI DllMain(HMODULE hMod, DWORD dwReason, LPVOID lpReserved)
{
	if (dwReason == DLL_PROCESS_ATTACH)
	{
		DisableThreadLibraryCalls(hMod);
		HANDLE hThread = CreateThread(nullptr, 0, MainThread, hMod, 0, nullptr);
		if (hThread) CloseHandle(hThread);
	}
	return TRUE;
}