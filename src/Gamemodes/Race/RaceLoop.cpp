#include "Gamemodes/Race/RaceStateInternal.h"
#include <cctype>
#include <cmath>

namespace Mode_Race
{
	using namespace Session;

	void ProcessIdle(NeuroMarbles& client, MarblesGameState& state, int searchTick)
	{
		ENeuroState currentState = state.CurrentState.load(std::memory_order_acquire);

		if (pendingMapOp != EPendingMapOp::None)
		{
			if (currentState != STAGE_Race_Map_Select)
			{
				CancelPendingRandomize(client, "Cancelled map operation because the game state changed.");
			}
			else
			{
				const auto now = std::chrono::steady_clock::now();

				if (pendingMapOp == EPendingMapOp::Randomize)
				{
					const bool bReady = (now >= pendingMapMinWaitTime && Mode_Menu::AreRaceMapsReady(pendingMapCategory));
					const bool bFinishedEmpty = (now >= (pendingMapMinWaitTime + std::chrono::seconds(1)) &&
						!Mode_Menu::IsRaceCategoryLoading(pendingMapCategory));

					if (bReady || bFinishedEmpty)
					{
						const PendingAction completedAction = std::move(pendingMapAction);
						const Mode_Menu::ERaceMapCategory completedCategory = pendingMapCategory;
						pendingMapOp = EPendingMapOp::None;
						pendingMapAction = {};
						pendingMapMinWaitTime = {};
						pendingMapDeadline = {};
						pendingSearchSawLoading = false;

						std::string resp;
						const bool bOk = FinishRandomizeNow(client, state, completedCategory, completedAction, resp);
						if (completedAction.HasNeuroResponse)
						{
							client.sendActionResultById(completedAction.ResponseId, bOk, resp);
						}

						currentState = state.CurrentState.load(std::memory_order_acquire);
					}
					else if (now >= pendingMapDeadline)
					{
						const Mode_Menu::ERaceMapCategory timedOutCategory = pendingMapCategory;
						Logger::Printf("[STAGE 3] Timed out waiting for '%s' map list to load.\n",
							Mode_Menu::RaceMapCategoryToString(timedOutCategory));
						CancelPendingRandomize(client, std::string("Timed out waiting for ") +
							Mode_Menu::RaceMapCategoryToString(timedOutCategory) + " maps to load.");
					}
				}
				else if (pendingMapOp == EPendingMapOp::SwitchCategory)
				{
					const bool bLoading = Mode_Menu::IsRaceCategoryLoading(pendingMapCategory);
					if (bLoading)
					{
						pendingSearchSawLoading = true;
					}

					const bool bReady = !bLoading && (pendingSearchSawLoading || now >= pendingMapMinWaitTime);
					if (bReady)
					{
						const PendingAction completedAction = std::move(pendingMapAction);
						const Mode_Menu::ERaceMapCategory completedCategory = pendingMapCategory;
						pendingMapOp = EPendingMapOp::None;
						pendingMapAction = {};
						pendingMapMinWaitTime = {};
						pendingMapDeadline = {};
						pendingSearchSawLoading = false;

						std::string resp;
						const bool bOk = FinishSwitchCategoryNow(client, completedCategory, false, resp);
						if (completedAction.HasNeuroResponse)
						{
							client.sendActionResultById(completedAction.ResponseId, bOk, resp);
						}
					}
					else if (now >= pendingMapDeadline)
					{
						const Mode_Menu::ERaceMapCategory timedOutCategory = pendingMapCategory;
						Mode_Menu::ERaceMapCategory actualCategory = Mode_Menu::ERaceMapCategory::Standard;
						if (Mode_Menu::GetCurrentRaceMapCategory(actualCategory))
						{
							SyncCommunityActionsForCategory(client, actualCategory);
						}
						Logger::Printf("[STAGE 3] Timed out waiting for '%s' tab to finish loading.\n",
							Mode_Menu::RaceMapCategoryToString(timedOutCategory));
						CancelPendingRandomize(client, std::string("Timed out waiting for ") +
							Mode_Menu::RaceMapCategoryToString(timedOutCategory) + " tab to load.");
					}
				}
				else if (pendingMapOp == EPendingMapOp::CommunitySearch)
				{
					const bool bFetching = Mode_Menu::IsCommunityMapsFetching();
					if (bFetching)
					{
						pendingSearchSawLoading = true;
					}

					const bool bReady = !bFetching && (pendingSearchSawLoading || now >= pendingMapMinWaitTime);
					if (bReady)
					{
						const PendingAction completedAction = std::move(pendingMapAction);
						const bool bWasReset = pendingSearchWasReset;
						const std::string completedQuery = std::move(pendingSearchQuery);
						pendingMapOp = EPendingMapOp::None;
						pendingMapAction = {};
						pendingMapMinWaitTime = {};
						pendingMapDeadline = {};
						pendingSearchSawLoading = false;
						pendingSearchWasReset = false;
						pendingSearchQuery.clear();

						std::string resp;
						const bool bOk = FinishCommunitySearchNow(client, resp, bWasReset, completedQuery);
						if (completedAction.HasNeuroResponse)
						{
							client.sendActionResultById(completedAction.ResponseId, bOk, resp);
						}
					}
					else if (now >= pendingMapDeadline)
					{
						Logger::Printf("[STAGE 3] Timed out waiting for Community map search results.\n");
						CancelPendingRandomize(client, "Timed out waiting for Community map search results.");
					}
				}
			}
		}
		else if (currentState == STAGE_Race_Map_Select && lastState == STAGE_Race_Map_Select && (searchTick % 25 == 0))
		{
			Mode_Menu::ERaceMapCategory activeCategory = Mode_Menu::ERaceMapCategory::Standard;
			if (Mode_Menu::GetCurrentRaceMapCategory(activeCategory))
			{
				SyncCommunityActionsForCategory(client, activeCategory);
				if (activeCategory == Mode_Menu::ERaceMapCategory::Community)
				{
					if (Mode_Menu::SyncCommunityManualUiReset())
					{
						hasPerformedCommunitySearch = false;
						SyncCommunitySelectIndexAction(client, Mode_Menu::GetFilteredCommunityMapCount());
					}
				}
			}
		}

		bool bSendCompletedExitResult = false;
		bool bCompletedExitSuccess = false;
		PendingAction completedExitAction{};
		std::string completedExitResp;

		if (pendingExitToMenu)
		{
			if (currentState != STAGE_Race_Game_At_Results)
			{
				CancelPendingExitToMenu(client, "Cancelled returning to menu because the game state changed.");
				state.bIsLoadingScreen.store(false, std::memory_order_release);
			}
			else
			{
				const auto now = std::chrono::steady_clock::now();
				if (now >= pendingExitNextPollTime)
				{
					pendingExitNextPollTime = now + std::chrono::milliseconds(150);

					const bool bMapSelectActive = Mode_Menu::IsRaceMapSelectionActive();
					const bool bExpSelectorActive = !bMapSelectActive && Mode_Menu::IsExperienceSelectorActive();
					if ((bMapSelectActive || bExpSelectorActive) &&
						pendingExitDetectedMenuTime == std::chrono::steady_clock::time_point{})
					{
						pendingExitDetectedMenuTime = now;
						Logger::Printf("[STAGE 8] Main menu UI detected; waiting 5s loading delay before enabling actions...\n");
					}

					const bool bPostLoadDelayElapsed =
						(now >= pendingExitMinWaitTime) &&
						(pendingExitDetectedMenuTime != std::chrono::steady_clock::time_point{}) &&
						(now >= pendingExitDetectedMenuTime + kPostLoadActionDelay);

					bool bMapsStillLoading = false;
					if (bPostLoadDelayElapsed && bMapSelectActive)
					{
						Mode_Menu::ERaceMapCategory activeCat = Mode_Menu::ERaceMapCategory::Standard;
						if (Mode_Menu::GetCurrentRaceMapCategory(activeCat))
						{
							bMapsStillLoading = Mode_Menu::IsRaceCategoryLoading(activeCat);
						}
					}

					if (bPostLoadDelayElapsed &&
						(bExpSelectorActive || (bMapSelectActive && (!bMapsStillLoading || now >= pendingExitDeadline))))
					{
						if (bMapSelectActive)
						{
							const bool bAlreadyUnregistered = pendingExitResultsUnregistered;
							completedExitAction = std::move(pendingExitAction);
							ResetRaceSessionState(state, true);
							if (bAlreadyUnregistered)
							{
								lastState = static_cast<ENeuroState>(-1);
							}
							state.CurrentState.store(STAGE_Race_Map_Select, std::memory_order_release);
							currentState = STAGE_Race_Map_Select;
							bSendCompletedExitResult = true;
							bCompletedExitSuccess = true;
							completedExitResp = "I have returned to the race track selection menu.";
							Logger::Printf("[STAGE 8] Race map selection ready after loading delay; transitioning to STAGE_Race_Map_Select.\n");
						}
						else
						{
							const ENeuroState prevStageForUnreg = pendingExitResultsUnregistered
								? static_cast<ENeuroState>(-1)
								: lastState;
							completedExitAction = std::move(pendingExitAction);
							ResetRaceSessionState(state, true);
							state.CurrentState.store(STAGE_Gamemode_Select, std::memory_order_release);
							RegisterAnAction(EActionRegistry::Unregister, prevStageForUnreg, STAGE_Gamemode_Select, client);
							RegisterAnAction(EActionRegistry::Register, prevStageForUnreg, STAGE_Gamemode_Select, client);
							client.sendContext("We are at the game mode selection screen. Please select the gamemode for chat to play!", true);
							lastState = STAGE_Gamemode_Select;
							if (completedExitAction.HasNeuroResponse)
							{
								client.sendActionResultById(completedExitAction.ResponseId, true, "I have returned to the gamemode selection menu.");
							}
							Logger::Printf("[STAGE 8] Experience selector ready after loading delay; transitioning to STAGE_Gamemode_Select.\n");
							return;
						}
					}
					else if (now >= pendingExitDeadline)
					{
						if (Mode_Menu::IsMainMenuWorldActive())
						{
							const bool bAlreadyUnregistered = pendingExitResultsUnregistered;
							completedExitAction = std::move(pendingExitAction);
							ResetRaceSessionState(state, true);
							if (bAlreadyUnregistered)
							{
								lastState = static_cast<ENeuroState>(-1);
							}
							state.CurrentState.store(STAGE_Race_Map_Select, std::memory_order_release);
							currentState = STAGE_Race_Map_Select;
							bSendCompletedExitResult = true;
							bCompletedExitSuccess = true;
							completedExitResp = "Returned to the main menu world.";
							Logger::Printf("[STAGE 8] Main menu world active at exit deadline; transitioning to STAGE_Race_Map_Select.\n");
						}
						else
						{
							const bool bNeedReregisterResults = pendingExitResultsUnregistered;
							Logger::Printf("[STAGE 8] Timed out waiting for race menu to load after clicking Return to Race Menu.\n");
							CancelPendingExitToMenu(client, "Timed out waiting to return to the race menu.");
							state.bIsLoadingScreen.store(false, std::memory_order_release);
							if (bNeedReregisterResults)
							{
								RegisterAnAction(EActionRegistry::Register, static_cast<ENeuroState>(-1), STAGE_Race_Game_At_Results, client);
							}
						}
					}
				}
			}
		}

		if (currentState == STAGE_Race_Game_Joining)
		{
			if (IsRaceJoinable() && lastState == STAGE_Race_Game_Joining)
			{
				state.bIsLoadingScreen.store(false, std::memory_order_release);
				if (!raceJoinActionsRegistered)
				{
					raceJoinActionsRegistered = true;
					RegisterAnAction(EActionRegistry::Register, static_cast<ENeuroState>(-1), STAGE_Race_Game_Joining, client);
				}
				if (!joinableSent)
				{
					std::string lobbyInfo = GetRaceLobbyContextInfo();
					std::string joinMsg = "The race has loaded and the lobby is open for !play!";
					if (!lobbyInfo.empty())
						joinMsg += " [" + lobbyInfo + "]";
					else
						joinMsg += GetRaceModeJoinInfo();

					client.sendContext(joinMsg, false);
					joinableSent = true;
				}
			}
		}
		else if (!pendingExitToMenu && state.bIsLoadingScreen.load(std::memory_order_acquire))
		{
			state.bIsLoadingScreen.store(false, std::memory_order_release);
		}

		if (currentState == STAGE_Race_Game_Waiting)
		{
			ConfigureProceduralSurvivalSoloGrace(false);
		}

		if ((currentState == STAGE_Race_Game_Waiting) && !lobbyFull)
		{
			const auto lobbyNow = std::chrono::steady_clock::now();
			const int totalJoined = GetRaceTotalPlayerCount();
			joinedPlayers = totalJoined;

			if (maxLobbySize > 0 && totalJoined >= maxLobbySize)
			{
				char buffer[256];
				snprintf(buffer, sizeof(buffer),
					"The lobby is full (%d/%d players joined)! Ready to start the race.",
					totalJoined, maxLobbySize);
				client.sendContext(std::string(buffer), false);
				telemetry.lastReportedJoinedPlayers = totalJoined;
				telemetry.lastJoinReportTime = lobbyNow;
				lobbyFull = true;
			}
			else if (totalJoined > telemetry.lastReportedJoinedPlayers)
			{
				const int delta = totalJoined - telemetry.lastReportedJoinedPlayers;
				const bool bFirstJoin = (telemetry.lastReportedJoinedPlayers == 0);
				const bool bMilestone = (delta >= 5);
				const bool bCooldownReady = (telemetry.lastJoinReportTime != std::chrono::steady_clock::time_point{}) &&
					((lobbyNow - telemetry.lastJoinReportTime) >= std::chrono::seconds(4));

				if (bFirstJoin || bMilestone || bCooldownReady)
				{
					char buffer[256];
					if (maxLobbySize > 0)
					{
						snprintf(buffer, sizeof(buffer),
							"Lobby update: %d of %d player(s) joined so far.",
							totalJoined, maxLobbySize);
					}
					else
					{
						snprintf(buffer, sizeof(buffer),
							"Lobby update: %d player(s) joined so far.",
							totalJoined);
					}

					client.sendContext(std::string(buffer), true);
					telemetry.lastReportedJoinedPlayers = totalJoined;
					telemetry.lastJoinReportTime = lobbyNow;
				}
			}
		}

		////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
		//          Checking modifier expirations (on GameThread)
		//

		if (state.IsGravityModified)
		{
			if (std::chrono::steady_clock::now() >= state.GravityResetTime)
			{
				ApplyGravity(state.OriginalGravityZ);
				state.IsGravityModified = false;

				std::cout << "[Action]: Gravity duration expired. Reset to normal " << state.OriginalGravityZ << std::endl;
			}
		}

		for (auto it = state.ActiveMassModifiers.begin(); it != state.ActiveMassModifiers.end(); )
		{
			if (std::chrono::steady_clock::now() >= it->ResetTime)
			{
				int32_t d; float df;
				if (it->MarblePtr && MemoryHelpers::SafeRead4Bytes(reinterpret_cast<uintptr_t>(it->MarblePtr), &d, &df))
				{
					it->MarblePtr->SetMassInKgs(it->OriginalMass);
					std::cout << "[Action]: Marble mass duration expired. Reset to original " << it->OriginalMass << std::endl;
				}

				it = state.ActiveMassModifiers.erase(it);
			}
			else
			{
				++it;
			}
		}

		for (auto it = state.ActiveSizeModifiers.begin(); it != state.ActiveSizeModifiers.end(); )
		{
			if (std::chrono::steady_clock::now() >= it->ResetTime)
			{
				int32_t d; float df;
				if (it->MarblePtr && MemoryHelpers::SafeRead4Bytes(reinterpret_cast<uintptr_t>(it->MarblePtr), &d, &df))
				{
					SDK::FVector normalScale;
					normalScale.X = it->OriginalScale;
					normalScale.Y = it->OriginalScale;
					normalScale.Z = it->OriginalScale;

					it->MarblePtr->SetActorScale3D(normalScale);
					std::cout << "[Action]: Marble size duration expired. Reset to original " << it->OriginalScale << std::endl;
				}

				it = state.ActiveSizeModifiers.erase(it);
			}
			else
			{
				++it;
			}
		}

		//
		//
		////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

		if (currentState != lastState)
		{
			RegisterAnAction(EActionRegistry::Unregister, lastState, currentState, client);
			RegisterAnAction(EActionRegistry::Register, lastState, currentState, client);

			switch (currentState)
			{
			case STAGE_Race_Map_Select:
			{
				Mode_Menu::ERaceMapCategory activeCategory = Mode_Menu::ERaceMapCategory::Standard;
				Mode_Menu::GetCurrentRaceMapCategory(activeCategory);
				std::string msg = std::string("We need to pick a track to race on! Currently selected category: ") +
					Mode_Menu::RaceMapCategoryToString(activeCategory) +
					". Use randomize_race_map to pick a random track in the current category, switch_race_category ('standard', 'laps', or 'community') to switch track tabs, or menu_go_back to return to mode selection.";
				if (activeCategory == Mode_Menu::ERaceMapCategory::Community)
				{
					msg += " In Community mode, you can also use search_community_maps (and select_community_map_index once search results are narrowed below 20).";
				}
				client.sendContext(msg, true);
				break;
			}
			case STAGE_Race_Lobby_Start:
				client.sendContext("The track has been selected. Start the lobby so chat can join, or go back if you want a different map!", true);
				break;
			case STAGE_Race_Game_Joining:
				client.sendContext("Loading into the race map... The lobby will open shortly.", true);
				break;
			case STAGE_Race_Game_At_Results:
				client.sendContext("The race results are on screen. Would you like to return to menu or play another random map?", true);
				break;
			}

			lastState = currentState;
		}

		if (bSendCompletedExitResult && completedExitAction.HasNeuroResponse)
		{
			client.sendActionResultById(completedExitAction.ResponseId, bCompletedExitSuccess, completedExitResp);
		}


		switch (currentState)
		{
		case STAGE_Race_Game_Started:
		{
			const auto now = std::chrono::steady_clock::now();
			if (!raceStartedActionsRegistered)
			{
				ConfigureProceduralSurvivalSoloGrace(false);
			}
			if (bCinematicCameraActive)
			{
				UpdateCinematicCamera(bCustomCameraDistanceActive, desiredRaceCameraDistance);
			}
			else if (raceStartedActionsRegistered && now >= nextCinematicCameraRetryTime)
			{
				SetCameraSelfCharacterName(state.ActiveCharacterName);
				std::string cineTargetName;
				if (SetCinematicCameraEnabled(true, &cineTargetName))
				{
					bCinematicCameraActive = true;
					Logger::Printf("[STAGE 6] Cinematic camera enabled (target=%s).\n",
						cineTargetName.empty() ? "<leader>" : cineTargetName.c_str());
				}
				else
				{
					nextCinematicCameraRetryTime = now + std::chrono::seconds(1);
				}
			}

			if (now < raceCommentaryReadyTime)
			{
				break;
			}

			if (!raceStartedActionsRegistered && now >= raceStartActionsReadyTime)
			{
				std::vector<NeuroIXWebsocket::Action> actionsToRegister = {
					actRaceFocusRandom
				};
				if (actRaceFocusPlayer) actionsToRegister.push_back(*actRaceFocusPlayer);
				if (actSetGlobalGravity) actionsToRegister.push_back(*actSetGlobalGravity);
				if (actSetMarbleMass) actionsToRegister.push_back(*actSetMarbleMass);
				if (actSetMarbleSize) actionsToRegister.push_back(*actSetMarbleSize);
				if (actSetCameraDistance) actionsToRegister.push_back(*actSetCameraDistance);
				if (Audio_Radio::actSetRadioStation) actionsToRegister.push_back(*Audio_Radio::actSetRadioStation);

				client.sendRegisterActions(actionsToRegister);

				SetCameraSelfCharacterName(state.ActiveCharacterName);
				std::string cineTargetName;
				if (SetCinematicCameraEnabled(true, &cineTargetName))
				{
					bCinematicCameraActive = true;
					Logger::Printf("[STAGE 6] Cinematic camera auto-enabled at race start (target=%s).\n",
						cineTargetName.empty() ? "<leader>" : cineTargetName.c_str());
				}
				else
				{
					nextCinematicCameraRetryTime = now + std::chrono::seconds(1);
					Logger::Printf("[STAGE 6] Warning: Could not enable cinematic camera at race start; will retry.\n");
				}

				LiveRaceSnapshot openingSnap;
				CollectLiveRaceSnapshot(state.ActiveCharacterName, openingSnap);
				client.sendContext(BuildRaceOpeningBriefing(openingSnap), true);
				telemetry.lastContextSentTime = now;
				telemetry.lastDigestSentTime = now;
				if (openingSnap.bValid)
				{
					telemetry.wasSelfInRace = openingSnap.bSelfInRace;
					telemetry.wasSelfAlive = openingSnap.bSelfAlive;
					telemetry.lastSelfRank = openingSnap.SelfRank;
					telemetry.lastSampleEliminatedCount = openingSnap.EliminatedCount;
					telemetry.wasEndTimerActive = openingSnap.bEndTimerActive;
				}
				raceStartedActionsRegistered = true;
			}

			std::string finishReason;
			if (!bIsWaitingForResults &&
				(raceStartedActionsRegistered || IsRaceWinnerWidgetVisible() || IsRaceResultsWidgetVisible()) &&
				IsRaceActuallyFinished(&finishReason))
			{
				Logger::Printf("[STAGE 6->7] Race finish detected (%s).\n", finishReason.c_str());
				if (bCinematicCameraActive)
				{
					bCinematicCameraActive = false;
					SetCinematicCameraEnabled(false);
				}
				state.CurrentState.store(STAGE_Race_Game_Finished, std::memory_order_release);
				raceFinishStep = 0;
				break;
			}

			if (now < telemetry.nextTelemetrySampleTime)
			{
				break;
			}
			telemetry.nextTelemetrySampleTime = now + std::chrono::seconds(1);

			LiveRaceSnapshot snap;
			if (!CollectLiveRaceSnapshot(state.ActiveCharacterName, snap) || !snap.bValid)
			{
				break;
			}

			// 1. Accumulate elimination deltas into batches so we emit fewer, larger silent elimination contexts (>=10 marbles)
			const int prevEliminatedCount = telemetry.lastSampleEliminatedCount;
			const bool bElimIncreasedThisTick = (snap.EliminatedCount > prevEliminatedCount);
			if (bElimIncreasedThisTick)
			{
				const int delta = snap.EliminatedCount - prevEliminatedCount;
				if (telemetry.elimBurstCount == 0 || telemetry.elimBurstWindowStart == std::chrono::steady_clock::time_point{})
				{
					telemetry.elimBurstWindowStart = now;
				}
				telemetry.elimBurstCount += delta;
				telemetry.elimLastIncreaseTime = now;
			}
			telemetry.lastSampleEliminatedCount = snap.EliminatedCount;

			// 2. Collect unseen HUD story / event feed highlights
			std::string newStory;
			if (!snap.AutoCameraStory.empty() && snap.AutoCameraStory != telemetry.lastAutoCamStory)
			{
				newStory = snap.AutoCameraStory;
				telemetry.lastAutoCamStory = snap.AutoCameraStory;
			}

			std::vector<std::string> newFeedItems;
			for (const auto& feedMsg : snap.FeedMessages)
			{
				if (std::find(telemetry.seenFeedEntries.begin(), telemetry.seenFeedEntries.end(), feedMsg) ==
					telemetry.seenFeedEntries.end())
				{
					newFeedItems.push_back(feedMsg);
					telemetry.seenFeedEntries.push_back(feedMsg);
					if (telemetry.seenFeedEntries.size() > 24)
					{
						telemetry.seenFeedEntries.erase(telemetry.seenFeedEntries.begin());
					}
				}
			}

			// 3. Leader tracking with 3-sample hysteresis
			const std::string polledLeader = !snap.TopRacers.empty() ? snap.TopRacers[0].Name : "";
			if (!polledLeader.empty())
			{
				if (TelemetryEqualsIgnoreCase(polledLeader, telemetry.observedLeader))
				{
					telemetry.consecutiveLeaderSamples++;
				}
				else
				{
					telemetry.previousLeader = telemetry.observedLeader;
					telemetry.observedLeader = polledLeader;
					telemetry.consecutiveLeaderSamples = 1;
				}
			}

			auto isInTopRacers = [&snap](const std::string& name) -> bool
			{
				if (name.empty())
					return false;
				for (const auto& r : snap.TopRacers)
				{
					if (TelemetryEqualsIgnoreCase(r.Name, name))
						return true;
				}
				return false;
			};

			const bool bRecentElimination = bElimIncreasedThisTick ||
				(telemetry.elimLastIncreaseTime != std::chrono::steady_clock::time_point{} &&
				 (now - telemetry.elimLastIncreaseTime) <= std::chrono::milliseconds(3000));
			const bool bLeaderEliminated =
				(snap.FinishedCount == 0) &&
				bRecentElimination &&
				!telemetry.lastAnnouncedLeader.empty() &&
				!TelemetryEqualsIgnoreCase(polledLeader, telemetry.lastAnnouncedLeader) &&
				!isInTopRacers(telemetry.lastAnnouncedLeader);

			// 4. Self (Neuro) transition detection
			bool bSelfJustFinished = false;
			bool bSelfJustEliminated = false;
			if (telemetry.wasSelfAlive && !snap.bSelfAlive && !telemetry.selfFinishedOrElimReported)
			{
				if (snap.FinishedCount > 0 && snap.SelfRank > 0 && snap.SelfRank <= snap.FinishedCount)
				{
					bSelfJustFinished = true;
					telemetry.selfFinishedOrElimReported = true;
				}
				else if ((snap.EliminatedCount > 0 && snap.FinishedCount == 0) ||
						 (bElimIncreasedThisTick && snap.SelfRank == 0))
				{
					bSelfJustEliminated = true;
					telemetry.selfFinishedOrElimReported = true;
				}
			}

			// 5. Priority event dispatch (at most one primary context message per sample)
			bool bSentEvent = false;

			// Priority 1: First-place finisher (critical milestone)
			if (!telemetry.sentFinished1st && snap.FinishedCount >= 1)
			{
				std::string winner = !snap.WinnerName.empty() ? snap.WinnerName : GetFirstPlaceFinishedPlayer();
				if (!winner.empty())
				{
					std::string msg = "FIRST PLACE FINISHER: " + winner + " crossed the finish line";
					if (!snap.WinnerTimeText.empty())
					{
						msg += " (" + snap.WinnerTimeText + ")";
					}
					msg += "! ";
					msg += std::to_string(snap.AliveCount) + " marble(s) still racing.";
					if (EmitRaceContext(client, msg, false, true, now))
					{
						telemetry.sentFinished1st = true;
						bSentEvent = true;
					}
				}
			}

			// Priority 2: Force race end countdown timer started
			if (!bSentEvent && snap.bEndTimerActive && !telemetry.wasEndTimerActive)
			{
				std::string msg = "Final countdown timer started (" + snap.EndTimerText + " remaining)! " +
					std::to_string(snap.AliveCount) + " marble(s) still on the course.";
				if (EmitRaceContext(client, msg, false, true, now))
				{
					bSentEvent = true;
				}
			}

			// Priority 3: Batched silent mass elimination context (>= 10 marbles eliminated).
			// Waits briefly for active wipeout waves to settle (or up to 6s max hold) + 10s cooldown
			// so we send fewer, larger combined elimination numbers instead of small frequent pings.
			constexpr int kMinEliminationContextCount = 10;
			const bool bElimCooldownReady =
				(telemetry.lastElimContextTime == std::chrono::steady_clock::time_point{}) ||
				((now - telemetry.lastElimContextTime) >= std::chrono::seconds(10));
			const bool bElimWaveSettled =
				(telemetry.elimLastIncreaseTime != std::chrono::steady_clock::time_point{}) &&
				((now - telemetry.elimLastIncreaseTime) >= std::chrono::milliseconds(2000));
			const bool bElimMaxHoldReached =
				(telemetry.elimBurstWindowStart != std::chrono::steady_clock::time_point{}) &&
				((now - telemetry.elimBurstWindowStart) >= std::chrono::milliseconds(6000));
			const bool bElimBatchReady = bElimWaveSettled || bElimMaxHoldReached || (snap.AliveCount == 0);

			if (!bSentEvent &&
				telemetry.elimBurstCount >= kMinEliminationContextCount &&
				bElimCooldownReady &&
				bElimBatchReady)
			{
				std::string msg = "Obstacle wipeout: " + std::to_string(telemetry.elimBurstCount) +
					" marbles were eliminated! " + std::to_string(snap.AliveCount) + " still racing";
				if (bLeaderEliminated)
				{
					msg += " (former leader " + telemetry.lastAnnouncedLeader + " was knocked out!)";
				}
				else if (bSelfJustEliminated)
				{
					msg += " (your marble got knocked out too!)";
				}
				msg += ".";

				if (EmitRaceContext(client, msg, true, false, now))
				{
					if (bLeaderEliminated && !polledLeader.empty())
					{
						telemetry.lastAnnouncedLeader = telemetry.observedLeader;
						telemetry.lastLeadChangeTime = now;
					}
					telemetry.elimBurstCount = 0;
					telemetry.elimBurstWindowStart = {};
					telemetry.lastElimContextTime = now;
					bSentEvent = true;
				}
			}

			// Priority 4: Leader eliminated without finishing
			if (!bSentEvent && bLeaderEliminated && !polledLeader.empty() && telemetry.consecutiveLeaderSamples >= 2)
			{
				std::string msg = "Huge upset! Leader " + telemetry.lastAnnouncedLeader +
					" was eliminated! " + polledLeader + " inherits 1st place";
				if (snap.TopRacers.size() >= 2 && snap.LeadGapMeters >= 0.0f)
				{
					char gapBuf[64];
					snprintf(gapBuf, sizeof(gapBuf), " with %s %.1fm behind",
						snap.TopRacers[1].Name.c_str(), snap.LeadGapMeters);
					msg += gapBuf;
				}
				msg += ".";

				if (EmitRaceContext(client, msg, false, false, now))
				{
					telemetry.lastAnnouncedLeader = telemetry.observedLeader;
					telemetry.lastLeadChangeTime = now;
					bSentEvent = true;
				}
			}

			// Priority 5: Final stretch alert (non-Laps race, leader within 35m of finish line)
			if (!bSentEvent &&
				!snap.bIsLapsMode &&
				snap.FinishedCount == 0 &&
				!telemetry.sentNearFinishAlert &&
				!snap.TopRacers.empty() &&
				snap.TopRacers[0].DistanceToFinishMeters >= 0.0f &&
				snap.TopRacers[0].DistanceToFinishMeters <= 35.0f)
			{
				char distBuf[64];
				snprintf(distBuf, sizeof(distBuf), "%.0fm", snap.TopRacers[0].DistanceToFinishMeters);
				std::string msg = std::string("Final stretch! ") + snap.TopRacers[0].Name +
					" is only " + distBuf + " from the finish line";
				if (snap.TopRacers.size() >= 2 && snap.LeadGapMeters >= 0.0f && snap.LeadGapMeters <= 15.0f)
				{
					char chaseBuf[64];
					snprintf(chaseBuf, sizeof(chaseBuf), ", with %s just %.1fm behind",
						snap.TopRacers[1].Name.c_str(), snap.LeadGapMeters);
					msg += chaseBuf;
				}
				msg += "!";

				if (EmitRaceContext(client, msg, false, false, now))
				{
					telemetry.sentNearFinishAlert = true;
					bSentEvent = true;
				}
			}

			// Priority 6: Confirmed lead change (before anyone finishes)
			if (!bSentEvent &&
				snap.FinishedCount == 0 &&
				!polledLeader.empty() &&
				telemetry.consecutiveLeaderSamples >= 3 &&
				!TelemetryEqualsIgnoreCase(telemetry.observedLeader, telemetry.lastAnnouncedLeader) &&
				(telemetry.lastLeadChangeTime == std::chrono::steady_clock::time_point{} ||
				 (now - telemetry.lastLeadChangeTime) >= std::chrono::seconds(6)))
			{
				std::string msg;
				if (!telemetry.lastAnnouncedLeader.empty())
				{
					msg = telemetry.observedLeader + " overtook " + telemetry.lastAnnouncedLeader + " for 1st place";
				}
				else
				{
					msg = telemetry.observedLeader + " has taken the early lead in 1st place";
				}

				if (snap.TopRacers.size() >= 2)
				{
					msg += ", ahead of " + snap.TopRacers[1].Name;
					if (snap.LeadGapMeters >= 0.0f)
					{
						char gapBuf[32];
						snprintf(gapBuf, sizeof(gapBuf), " by %.1fm", snap.LeadGapMeters);
						msg += gapBuf;
					}
				}
				msg += "!";

				if (EmitRaceContext(client, msg, false, false, now))
				{
					telemetry.lastAnnouncedLeader = telemetry.observedLeader;
					telemetry.lastLeadChangeTime = now;
					bSentEvent = true;
				}
			}

			// Priority 7: Self (Neuro) marble milestones
			const bool bSelfTookLead = snap.bSelfInRace && snap.bSelfAlive && snap.SelfRank == 1 && telemetry.lastSelfRank != 1;
			const bool bSelfTop3 = snap.bSelfInRace && snap.bSelfAlive && snap.SelfRank > 0 && snap.SelfRank <= 3 &&
				(telemetry.lastSelfRank == 0 || telemetry.lastSelfRank > 3);
			if (!bSentEvent &&
				snap.bSelfInRace &&
				(bSelfJustFinished || bSelfJustEliminated || bSelfTookLead || bSelfTop3) &&
				(bSelfJustFinished || bSelfJustEliminated ||
				 telemetry.lastSelfContextTime == std::chrono::steady_clock::time_point{} ||
				 (now - telemetry.lastSelfContextTime) >= std::chrono::seconds(8)))
			{
				std::string msg;
				if (bSelfJustFinished)
				{
					msg = "Your marble crossed the finish line in #" + std::to_string(snap.SelfRank) + " place!";
				}
				else if (bSelfJustEliminated)
				{
					msg = "Your marble was eliminated! (" + std::to_string(snap.AliveCount) + " marbles still racing.)";
				}
				else if (bSelfTookLead)
				{
					msg = "Your marble just moved into 1st place!";
				}
				else
				{
					msg = "Your marble climbed into the Top 3 (currently #" + std::to_string(snap.SelfRank) + ")!";
				}

				const bool bLoudSelf = bSelfJustFinished || bSelfJustEliminated || bSelfTookLead;
				if (EmitRaceContext(client, msg, !bLoudSelf, false, now))
				{
					telemetry.lastSelfContextTime = now;
					bSentEvent = true;
				}
			}

			// Priority 8: Close 1st/2nd battle
			if (!bSentEvent &&
				snap.FinishedCount == 0 &&
				snap.TopRacers.size() >= 2 &&
				snap.LeadGapMeters >= 0.0f &&
				snap.LeadGapMeters <= 6.0f &&
				(telemetry.lastBattleContextTime == std::chrono::steady_clock::time_point{} ||
				 (now - telemetry.lastBattleContextTime) >= std::chrono::seconds(15)))
			{
				char msgBuf[256];
				snprintf(msgBuf, sizeof(msgBuf),
					"Close battle for 1st: %s leads %s by just %.1fm!",
					snap.TopRacers[0].Name.c_str(),
					snap.TopRacers[1].Name.c_str(),
					snap.LeadGapMeters);
				if (EmitRaceContext(client, std::string(msgBuf), true, false, now))
				{
					telemetry.lastBattleContextTime = now;
					bSentEvent = true;
				}
			}

			// Priority 9: Smart periodic situation digest (every >=14s, skipped if unchanged or recent event)
			if (!bSentEvent &&
				(telemetry.lastDigestSentTime == std::chrono::steady_clock::time_point{} ||
				 (now - telemetry.lastDigestSentTime) >= std::chrono::seconds(14)) &&
				(telemetry.lastContextSentTime == std::chrono::steady_clock::time_point{} ||
				 (now - telemetry.lastContextSentTime) >= std::chrono::seconds(10)))
			{
				std::string signature;
				std::string digest = BuildLiveRaceDigest(snap, newStory, newFeedItems, signature);
				if (!digest.empty() && signature != telemetry.lastDigestSignature)
				{
					if (EmitRaceContext(client, digest, true, false, now))
					{
						telemetry.lastDigestSentTime = now;
						telemetry.lastDigestSignature = std::move(signature);
					}
				}
			}

			telemetry.wasEndTimerActive = snap.bEndTimerActive;
			telemetry.wasSelfInRace = snap.bSelfInRace;
			telemetry.wasSelfAlive = snap.bSelfAlive;
			if (snap.SelfRank > 0)
			{
				telemetry.lastSelfRank = snap.SelfRank;
			}
			break;
		}


		case STAGE_Race_Game_Finished:
		{
			auto now = std::chrono::steady_clock::now();
			if (raceFinishStep == 0)
			{
				CaptureWinnerWidgetResultsSnapshot();
				raceFinishStepTime = now + std::chrono::seconds(3);
				raceFinishDeadline = now + std::chrono::seconds(10);
				raceFinishStep = 1;
			}
			else if (raceFinishStep == 1 && now >= raceFinishStepTime)
			{
				CaptureWinnerWidgetResultsSnapshot();
				if (IsRaceResultsWidgetVisible())
				{
					Logger::Printf("[Action]: Race results screen already visible.\n");
					raceFinishStepTime = now + std::chrono::milliseconds(500);
					raceFinishDeadline = now + std::chrono::seconds(5);
					raceFinishStep = 2;
				}
				else if (ForceProceedToResults(false))
				{
					Logger::Printf("[Action]: Race finished, continue button pressed.\n");
					raceFinishStepTime = now + std::chrono::seconds(1);
					raceFinishDeadline = now + std::chrono::seconds(6);
					raceFinishStep = 2;
				}
				else if (now >= raceFinishDeadline)
				{
					if (ForceProceedToResults(true))
					{
						Logger::Printf("[Action]: Race finished, forced continue button after awaiting results timeout.\n");
						raceFinishStepTime = now + std::chrono::seconds(1);
						raceFinishDeadline = now + std::chrono::seconds(4);
					}
					else
					{
						Logger::Printf("[Action]: Timed out waiting for visible RaceWinnerWidgetY2; checking results screen directly.\n");
						raceFinishStepTime = now;
						raceFinishDeadline = now + std::chrono::seconds(2);
					}
					raceFinishStep = 2;
				}
				else
				{
					raceFinishStepTime = now + std::chrono::milliseconds(250);
				}
			}
			else if (raceFinishStep == 2 && now >= raceFinishStepTime)
			{
				if (!HasRaceResultsPopulated() && now < raceFinishDeadline)
				{
					raceFinishStepTime = now + std::chrono::milliseconds(200);
					break;
				}

				std::string top10 = ProcessRaceResults(10);
				LiveRaceSnapshot endSnap;
				CollectLiveRaceSnapshot(state.ActiveCharacterName, endSnap);

				std::string msg = endSnap.bIsSurvivalMode ? "The procedural survival run" : "The race";
				if (endSnap.bValid && !endSnap.MapName.empty())
				{
					msg.append(" on ");
					msg.append(endSnap.MapName);
				}
				msg.append(" has finished! ");
				if (endSnap.bIsSurvivalMode)
				{
					msg.append("Pieces survived: ");
					msg.append(std::to_string(endSnap.SurvivalPiecesSurvived));
					msg.append(". ");
				}
				msg.append("Out of ");
				msg.append(std::to_string(GetRaceTotalPlayerCount()));
				msg.append(" players, ");
				msg.append(std::to_string(GetRaceFinishedPlayerCount()));
				msg.append(" finished and ");
				msg.append(std::to_string(GetRaceDeadPlayerCount()));
				msg.append(" were eliminated. Top 10 results:\n");
				msg.append(top10);
				client.sendContext(msg, false);

				// Destroy the saved UE pointers
				state.ActiveMassModifiers.clear();
				state.ActiveSizeModifiers.clear();
				state.IsGravityModified = false;

				raceFinishStep = 0;
				raceFinishDeadline = {};
				state.CurrentState.store(STAGE_Race_Game_At_Results, std::memory_order_release);
			}
			break;
		}


		case STAGE_Race_Game_At_Results:
			if (!pendingExitToMenu)
			{
				AutoScrollRaceResults(searchTick);
			}
			break;
		}
	}
}
