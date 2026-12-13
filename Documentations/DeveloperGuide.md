# Programmer's & Contributor's Guide

Welcome to the **Neuro Marbles On Stream** developer documentation! This guide explains how the mod works under the hood, how its threading and Unreal Engine integration stay safe, how each subsystem is structured, and how to add new actions, features, or gamemodes.

---

## Table of Contents

1. [Architecture Overview](#1-architecture-overview)
2. [Directory & File Map](#2-directory--file-map)
3. [Threading Model & Startup / Shutdown Lifecycle](#3-threading-model--startup--shutdown-lifecycle)
4. [Unreal Engine & SDK Safety Rules](#4-unreal-engine--sdk-safety-rules)
5. [State Machine & Action Flow](#5-state-machine--action-flow)
6. [How to Add a New Neuro Action](#6-how-to-add-a-new-neuro-action)
7. [How to Add a New Gamemode](#7-how-to-add-a-new-gamemode)
8. [Subsystem Deep Dives](#8-subsystem-deep-dives)
   - [GameThreadHook & Frame Pacer](#81-gamethreadhook--frame-pacer)
   - [Broadcast Camera System](#82-broadcast-camera-system)
   - [Internal Track-Distance Placement List](#83-internal-track-distance-placement-list)
   - [Live Race Telemetry & Commentary](#84-live-race-telemetry--commentary)
   - [Online Radio, Loading Screens & Twitch Overrides](#85-online-radio-loading-screens--twitch-overrides)
9. [Updating the Mod After a Game Patch](#9-updating-the-mod-after-a-game-patch)
10. [Online / Backend Integrity Guidelines](#10-online--backend-integrity-guidelines)
11. [Debugging, Building & Contribution Checklist](#11-debugging-building--contribution-checklist)

---

## 1. Architecture Overview

**Neuro Marbles On Stream** is a native Windows x64 C++ DLL (deployed as `scripts/Neuro_marbles.asi` via Ultimate-ASI-Loader) injected into *Marbles On Stream* (Unreal Engine 5). It bridges the game's live Unreal `UObject` world with the [Neuro SDK](https://github.com/VedalAI/neuro-sdk) over WebSockets (`IXWebSocket`) and a read-only Twitch IRC admin channel.

```text
+-----------------------------------+        +-----------------------------------+
|      Neuro Server (WebSocket)     |        |    Twitch IRC WSS (Read-Only)     |
|  actions / context / action_res   |        |  !#override_state/button/action   |
+-----------------+-----------------+        +-----------------+-----------------+
                  | (WS Thread)                                | (Twitch Thread)
                  v                                            v
     NeuroMarbles::handleAction()                 TwitchChatClient::HandleIrcLine()
     - Validates schema & cooldowns               - Verifies AdminUsers + sanitizes
     - Pushes PendingAction to queue              - Pushes TwitchOverride to queue
                  |                                            |
                  +---------------------+----------------------+
                                        | (mutex-protected queues)
                                        v
+--------------------------------------------------------------------------------+
|                         UNREAL ENGINE GAME THREAD                              |
|  Hooked_WndProc (src/Core/GameThreadHook.cpp)                                  |
|   - 10ms WM_TIMER -> Main Tick Callback (src/Core/Main.cpp)                    |
|       1. LoadingScreenManager::Tick()                                          |
|       2. Drain Twitch OverrideQueue & PendingAction queue                      |
|       3. Route to Mode_Menu / Mode_Race / Mode_Royale / Audio_Radio            |
|       4. Run idle loop, telemetry, camera watchdog, modifier expiration        |
|   - 2ms coalesced kFastFrameMsg -> Fast Camera Callback (only during spring    |
|       camera overrides so custom camera angles stay render-frame-synced)       |
+--------------------------------------------------------------------------------+
                                        |
                                        v
                     Unreal Engine 5 Live World (SDK)
```

**Core Design Principle:** Network I/O, audio decoding, and image downloads run on background threads; **100% of Unreal Engine `UObject` reads, writes, `ProcessEvent` calls, and physics/camera mutations run exclusively on the Unreal GameThread.**

---

## 2. Directory & File Map

```text
Neuro_marbles/
|-- Neuro_marbles.sln / .vcxproj   Visual Studio C++ x64 project files
|-- SDK/                           Generated Unreal Engine SDK (not committed / generated per game build)
|-- Dependencies/                  OpenSSL & IXWebSocket static libs and headers
|-- json/json.hpp                  nlohmann/json single-header library
|-- Documentations/
|   |-- DeveloperGuide.md          This programmer's guide
|   `-- Twitch.md                  Twitch !#override_* command reference
`-- src/
    |-- Audio/
    |   |-- RadioPlayer.h/.cpp     Online HTTP/HTTPS radio playback + UE game music muting
    |-- Core/
    |   |-- Common.h               Common Windows/SDK/project includes
    |   |-- Config.h/.cpp          Case-sensitive config.txt loader & path resolution
    |   |-- DynamicMemory.h        Safe GObjects string lookup helpers
    |   |-- GameState.h            ENeuroState enum, MarblesGameState, PendingAction queue, cooldown store
    |   |-- GameThreadHook.h/.cpp  UnrealWindow WndProc subclassing + fast camera frame pacer
    |   |-- Logging.h/.cpp         Thread-safe console + timestamped file logger (Log_<ts>.txt)
    |   |-- Main.cpp               DllMain, MainThread, hotkeys (NUM1/END), main GameThread dispatch loop
    |   `-- Utils.h/.cpp           Safe memory reads, IsValidLiveUObject, UTF-8/UTF-16 helpers, widget inspector
    |-- Gamemodes/
    |   |-- GameModes.h            Shared action declarations & gamemode entry points
    |   |-- Menu/
    |   |   |-- Menu.h             Public menu API (categories, community search, button clicks, lobby size)
    |   |   |-- MenuInternal.h     Internal menu widget cache & helpers
    |   |   |-- Menu.cpp           Stage 0/1 action & idle handling (Welcome -> Gamemode Select)
    |   |   |-- MenuMaps.cpp       Standard / Laps / Community map list loading, search, and selection
    |   |   `-- MenuNavigation.cpp Button clicking, race mode click, GetMaxLobbySize()
    |   |-- Race/
    |   |   |-- Race.h             Public race structs (LiveRaceSnapshot, InternalPlacementSnapshot) & API
    |   |   |-- RaceInternal.h     Internal CachedUObject<T> template & shared race helpers
    |   |   |-- RaceStateInternal.h Session globals, RaceTelemetryState, async map/exit state
    |   |   |-- RaceCommon.cpp     GameMode/GameState/HUD/FinishLine getters, racer actor data, cache resets
    |   |   |-- RaceControls.cpp   Race match start, UI button presses, gravity, Procedural Survival solo grace
    |   |   |-- RaceCamera.cpp     Broadcast director tuning, occlusion recovery, obstacle spring angles, focus
    |   |   |-- RaceTelemetry.cpp  Track-distance placement list, live snapshot, results/podium extraction
    |   |   |-- RaceSession.cpp    Simple race action instances, session reset, commentary digest builders
    |   |   |-- RaceActions.cpp    ProcessAction() for all Race stages (map select -> results)
    |   |   `-- RaceLoop.cpp       ProcessIdle() for Race stages, telemetry dispatch, finish transitions
    |   `-- Royale/
    |       `-- Royale.cpp         Placeholder scaffolding for future Royale gamemode support
    |-- Integrations/
    |   `-- TwitchChat.h/.cpp      Read-only Twitch IRC WSS client + OverrideQueue
    |-- Neuro/
    |   |-- ActionRegistry.h/.cpp  Per-stage Register / Unregister action sets
    |   |-- ComplexActions.h/.cpp  JSON-schema action definitions (InitComplexActions / FreeComplexActions)
    |   `-- NeuroClient.h/.cpp     IXWebSocket Neuro SDK client, validation, cooldown checks, action queueing
    `-- UI/
        `-- LoadingScreenManager.h/.cpp  Background HTTPS image fetch + UE loading screen texture swap
```

---

## 3. Threading Model & Startup / Shutdown Lifecycle

### Threads in the Process

| Thread | Owner | Responsibility | Allowed to Touch `SDK::UObject`? |
|---|---|---|---|
| **Unreal GameThread** | Game (`UnrealWindow`) | Runs `Hooked_WndProc` (`WM_TIMER` tick + `kFastFrameMsg` camera tick) | **YES (only thread allowed)** |
| **MainThread** | `src/Core/Main.cpp` | Startup init, hotkey polling (`NUM1`, `END`, `LBUTTON`), hook watchdog, shutdown | **NO** |
| **Neuro WS Thread** | `IXWebSocket` (`NeuroClient.cpp`) | Receives WebSocket JSON commands, validates payloads/cooldowns, queues `PendingAction` | **NO** |
| **Twitch WS Thread** | `IXWebSocket` (`TwitchChat.cpp`) | Parses Twitch IRC `PRIVMSG`, checks `AdminUsers`, queues `TwitchOverride` | **NO** |
| **Fast Camera Pacer** | `GameThreadHook.cpp` | Sleeps idle; when spring camera active, posts coalesced `kFastFrameMsg` every `2ms` | **NO** |
| **Radio / Loading Threads** | `RadioPlayer.cpp` / `LoadingScreenManager.cpp` | Streams HTTP audio / fetches HTTPS loading images in background | **NO** |

### Startup Sequence (`src/Core/Main.cpp`)
1. `DllMain` (`DLL_PROCESS_ATTACH`) spawns `MainThread`.
2. `MainThread` waits 5 seconds for Unreal initialization, allocates a debug console, and initializes `Config`, `Logger`, `Audio_Radio`, `UI_LoadingScreen`, and `Mode_Race::InitComplexActions()`.
3. Reads `DebugWidgetInspector` from `config.txt` (if `0`, bot starts active automatically; if `1`, starts paused and left-clicks dump widget hierarchies on the GameThread).
4. Connects `NeuroMarbles` (checks `NEURO_SDK_WS_URL` env var first, then `config.txt`) and sends `startup`.
5. Starts `TwitchChatClient`, registers the main GameThread tick lambda via `GameThreadHook::SetTickCallback(...)`, and calls `GameThreadHook::EnsureHooksInstalled()`.

### Shutdown Sequence (Press `END`)
1. Sets `bBotActive = false` and signals `UI_LoadingScreen::BeginShutdown()` and `Audio_Radio::BeginShutdown()`.
2. Gives the GameThread up to ~150ms to restore muted UE game music before uninstalling hooks.
3. Calls `GameThreadHook::UninstallAllHooks()` (stops timer, joins fast pacer thread, restores original `WndProc`, drains in-flight hook calls).
4. Stops WebSocket clients, frees complex actions, shuts down subsystems and logger, and calls `FreeLibraryAndExitThread`.

---

## 4. Unreal Engine & SDK Safety Rules

When modifying or adding Unreal code, follow these rules strictly to prevent crashes and memory corruption:

1. **Never touch `SDK::UObject` off the GameThread.** Always queue work from network/background threads via `MarblesGameState::PushPendingAction()` or a mutex-protected struct and execute inside `GameThreadHook`'s callback.
2. **Always validate live UObjects.** Before dereferencing any `UObject*`, `AActor*`, `UWidget*`, or `UActorComponent*`, call `MemoryHelpers::IsValidLiveUObject(ptr)`. During map transitions or marble eliminations, actors can be pending-kill or garbage-collected between ticks.
3. **Never cache raw `UObject*` across ticks without index verification.** Use `Mode_Race::Internal::CachedUObject<T>` ([RaceInternal.h](../src/Gamemodes/Race/RaceInternal.h)), which stores both the pointer and `GObjects` `Index` and verifies `GObjects->GetByIndex(Index) == Ptr` + `IsA(T::StaticClass())`.
4. **Reset all caches on map transitions.** Any new cached pointer or per-race state must be cleared in `Mode_Race::ResetCachedRacePointers()` ([RaceCommon.cpp](../src/Gamemodes/Race/RaceCommon.cpp)) and/or `ResetRaceSessionState()` ([RaceSession.cpp](../src/Gamemodes/Race/RaceSession.cpp)).
5. **Check `GObjects->Num()` on every loop iteration.** Objects can spawn or despawn mid-scan; always guard `if (i >= SDK::UObject::GObjects->Num()) break;` and sweep backward (`initialCount - 1` down to `0`) when looking for recently spawned transient widgets/actors.
6. **`TScriptInterface` quirk.** Interface wrapper methods generated (such as `IRaceAutoCameraRouteProvider::GetRouteLength()`) invoke `AsUObject()->Class->GetFunction(...)`, which casts `this` directly to `UObject*`. Call them via `reinterpret_cast<InterfaceType*>(scriptInterface.GetObjectRef())` after verifying `GetObjectRef()` is live and exposes the `UFunction`, rather than calling on `GetInterfaceRef()`.
7. **Keep all C++ source files pure 7-bit ASCII.** Avoid smart quotes, em-dashes, or non-ASCII symbols in `.h`/`.cpp` files so MSVC and Rider never emit encoding warnings.
8. **Do not hand-edit `SDK/`.** The `SDK/` folder is generated. Keep all mod logic inside `src/`.

---

## 5. State Machine & Action Flow

The mod tracks the current game phase using `ENeuroState` ([GameState.h](../src/Core/GameState.h)):

| Value | Enum | Screen / Phase | Registered Actions |
|---:|---|---|---|
| `0` | `STAGE_Welcome_Continue` | Title / promo continue | `click_welcome_continue` |
| `1` | `STAGE_Gamemode_Select` | Gamemode selection | `select_race_mode`, `set_radio_station` |
| `2` | `STAGE_Race_Map_Select` | Race track selection | `randomize_race_map`, `switch_race_category`, `menu_go_back`, `set_radio_station`, plus community actions (`search_community_maps`, `select_community_map_index`) when on the Community tab |
| `3` | `STAGE_Race_Lobby_Start` | Map chosen, ready to open lobby | `race_start_lobby`, `menu_go_back`, `set_radio_station` |
| `4` | `STAGE_Race_Game_Joining` | Map loaded, waiting to join | `race_join_game`, `set_radio_station` |
| `5` | `STAGE_Race_Game_Waiting` | Joined lobby, waiting to start | `race_start_game`, `get_joined_players`, `kick_player`, `set_radio_station` |
| `6` | `STAGE_Race_Game_Started` | Active race (unlocked after 11s countdown) | `race_focus_first_place`, `race_focus_second_place`, `race_focus_third_place`, `race_focus_random_player`, `race_focus_player`, `set_camera_distance`, `set_global_gravity`, `set_marble_mass`, `set_marble_size`, `set_radio_station` |
| `7` | `STAGE_Race_Game_Finished` | Race ended, transitioning to results | *(none — automatic transition)* |
| `8` | `STAGE_Race_Game_At_Results` | Results podium / scoreboard | `result_next_random_map`, `result_exit_race_menu`, `set_radio_station` |

### How an Action Executes End-to-End

1. **Neuro sends `action`** over WebSocket -> `NeuroMarbles::handleAction()` ([NeuroClient.cpp](../src/Neuro/NeuroClient.cpp)).
2. **Fast validation & cooldown reservation (WS Thread)**: Checks `currentState`, parses & validates JSON schema parameters, and reserves any configured cooldown in `GetGlobalCooldowns()` under `GetGlobalCooldownsMutex()`.
   - If invalid or on cooldown -> immediately replies `sendActionResult(false, errorMsg)` without waking the GameThread.
   - If valid -> calls `gameState.PushPendingAction(...)`.
3. **GameThread execution (`Main.cpp` -> `ProcessAction`)**: Pops `PendingAction` and dispatches to `Audio_Radio::HandleAction`, `Mode_Menu::ProcessAction`, `Mode_Race::ProcessAction`, or `Mode_Royale::ProcessAction`.
4. **Action result**: Executes the Unreal logic on the GameThread and replies via `client.sendActionResultById(action.ResponseId, bSuccess, resp)`. If a cooldown-gated action fails at execution time (e.g., marble not found), it clears its cooldown key so Neuro can retry.
5. **State transitions**: Whenever `gameState.CurrentState` changes, the next tick in `ProcessIdle()` detects `currentState != lastState` and calls `RegisterAnAction(Unregister, ...)` followed by `RegisterAnAction(Register, ...)` ([ActionRegistry.cpp](../src/Neuro/ActionRegistry.cpp)).

---

## 6. How to Add a New Neuro Action

Use this checklist whenever adding a new action (example: an in-race action during `STAGE_Race_Game_Started`):

### Step 1 — Declare & Define the Action
- **No-parameter action**:
  - Declare `extern NeuroIXWebsocket::Action actMyAction;` in [src/Gamemodes/GameModes.h](../src/Gamemodes/GameModes.h).
  - Define it in [src/Gamemodes/Race/RaceSession.cpp](../src/Gamemodes/Race/RaceSession.cpp) with `empty_schema`.
- **Action with JSON parameters**:
  - Declare `extern NeuroIXWebsocket::Action* actMyAction;` in [src/Gamemodes/GameModes.h](../src/Gamemodes/GameModes.h).
  - Allocate it with its JSON schema inside `InitComplexActions()` and `delete` it inside `FreeComplexActions()` in [src/Neuro/ComplexActions.cpp](../src/Neuro/ComplexActions.cpp).

### Step 2 — Register & Unregister by Stage
- Edit [src/Neuro/ActionRegistry.cpp](../src/Neuro/ActionRegistry.cpp) under the matching `ENeuroState` case:
  - Add the action to `actionsToRegister` in the `EActionRegistry::Register` branch.
  - Add the exact action name string to `unregisterStageActions({ ... })` in the `EActionRegistry::Unregister` branch.

### Step 3 — Validate & Queue on the WebSocket Thread
- Edit `NeuroMarbles::handleAction()` in [src/Neuro/NeuroClient.cpp](../src/Neuro/NeuroClient.cpp):
  - Check `actionName == "my_action"` and the required `currentState`.
  - Validate JSON types/ranges via `parseObjectData(parsedData)`.
  - If the action has a cooldown, read it with `GetConfigInt(...)` and guard it under `GetGlobalCooldownsMutex()`.
  - Set `bQueueAction = true;`.

### Step 4 — Execute on the Unreal GameThread
- Implement the gameplay helper in the appropriate module (e.g., `RaceCamera.cpp`, `RaceControls.cpp`, or `RaceCommon.cpp`) and declare it in [src/Gamemodes/Race/Race.h](../src/Gamemodes/Race/Race.h).
- Handle `action.ActionName == "my_action"` in `Mode_Race::ProcessAction()` ([src/Gamemodes/Race/RaceActions.cpp](../src/Gamemodes/Race/RaceActions.cpp)):
  - If it runs during `STAGE_Race_Game_Started`, guard it with `if (!raceStartedActionsRegistered)` so it respects the 11-second start countdown.
  - Set `bSuccess` and a clear, concise `resp` string that gives Neuro useful feedback.
  - Clear any reserved cooldown on failure.

### Step 5 — Document It
- Add the new action and example `!#override_action` usage to [Documentations/Twitch.md](./Twitch.md) and summarize it in [Readme.md](../Readme.md).

---

## 7. How to Add a New Gamemode

`src/Gamemodes/Royale/Royale.cpp` is already wired as a stub. To implement a new gamemode:

1. **Add states** to `ENeuroState` in [src/Core/GameState.h](../src/Core/GameState.h) and update `IsRoyaleState()` (or add a new `Is<Mode>State()` helper) in [src/Core/Main.cpp](../src/Core/Main.cpp).
2. **Add menu entry action** (e.g., `select_royale_mode`) in `STAGE_Gamemode_Select` via `ActionRegistry.cpp`, `NeuroClient.cpp`, and `Mode_Menu::ProcessAction()`.
3. **Create a modular folder** under `src/Gamemodes/<Mode>/` (mirroring `src/Gamemodes/Race/` by splitting actions, loop, controls, and telemetry cleanly) and add new `.cpp`/`.h` files to `Neuro_marbles.vcxproj` and `Neuro_marbles.vcxproj.filters`.
4. **Register actions per stage** in [src/Neuro/ActionRegistry.cpp](../src/Neuro/ActionRegistry.cpp) and expose `ProcessAction` / `ProcessIdle` in [src/Gamemodes/GameModes.h](../src/Gamemodes/GameModes.h).
5. **Update state ID documentation** in [Documentations/Twitch.md](./Twitch.md).

---

## 8. Subsystem Deep Dives

### 8.1 GameThreadHook & Frame Pacer

Files: [GameThreadHook.h](../src/Core/GameThreadHook.h), [GameThreadHook.cpp](../src/Core/GameThreadHook.cpp)

- Subclasses the game's `UnrealWindow` via `SetWindowLongPtrW(..., GWLP_WNDPROC, ...)` and attaches a `10ms` `WM_TIMER` (`kTickTimerId`) to run the main mod loop safely on the UE GameThread without fragile `ProcessEvent` vtable detours.
- **High-Frequency Frame Pacer**: Because Windows quantizes `WM_TIMER` to ~`15.6ms` (64 Hz), moving a camera from `WM_TIMER` alone causes visible frame-pacing judder on 60/120/144+ Hz displays. `GameThreadHook` therefore includes a lightweight background pacer thread (`FastPacerThreadMain`) using `CREATE_WAITABLE_TIMER_HIGH_RESOLUTION` (`2ms` interval) and an atomic coalescing flag (`g_FastMsgPending`) that posts at most **one** queued `kFastFrameMsg` (`WM_APP + 0x054D`) to `UnrealWindow`.
  - When custom spring camera smoothing is inactive (default), `g_FastCameraTickActive` is `false` and the pacer sleeps calmly with near-zero CPU usage.
  - When a spring camera angle is active, `SetFastCameraTickActive(true)` engages 1:1 render-frame-synced camera updates.

### 8.2 Broadcast Camera System

File: [RaceCamera.cpp](../src/Gamemodes/Race/RaceCamera.cpp)

- **Default Broadcast Director**: On race start, `SetCinematicCameraEnabled(true)` activates the game's native `ARaceAutoCameraDirector` via `AMOSPlayerController::ToggleProceduralRaceCamera()`. Keeping `ViewTarget` on the director prevents unwanted player-card popups during automatic shot switching and occlusion recovery.
- **Collision-Free Further Framing**: `ConfigureDirectorSettings()` backs up the original `FRaceAutoCameraDirectorSettings` (restored on race end/disable), scales preferred/minimum/maximum distances outward (`kBaseDirectorDistanceScale = 1.40f`, scaled by `set_camera_distance`), and disables physical camera collision snagging (`CameraCollisionChannel = ECC_GameTraceChannel18`, zero probe/clearance/retraction).
- **Dynamic Styles & Rotation**: `SelectDirectorStyle()` scores scene metrics (`DirectorSceneMetrics`: speed, turn rate, vertical drop `minVelZ`, lead gap, pack spread, track distance to finish) to smoothly rotate through `WideBroadcast`, `HighCrane`, `SkylineAerial`, `TopDownOverview`, `HeroLowChase`, `CornerSweep`, `DropDive`, `DuelTight`, `PackHeli`, `FinalSprint`, and `ClearanceRecovery`, interspersed with live `DynamicOrbit` sweeps on open sky.
- **Transparent-Aware Occlusion Recovery**:
  - `TraceFirstOpaqueHit()` performs multi-hop `SphereTraceSingle` / `LineTraceSingle`, inspecting each hit's `UMaterialInterface::GetBlendMode()`, visibility flags, and glass keywords (`IsHitTransparentOrIgnored`). Transparent glass/translucent elements are skipped so recovery never triggers on see-through tubes or panels.
  - When opaque geometry blocks the closest active marbles:
    - At **`750ms`** (`kDirectorBlockedReplanMs`): switches to `ClearanceRecovery` style and calls `director->ForceReplan()`.
    - At **`1750ms`** (`kDirectorBlockedSeedRecoveryMs`): runs `TrySeedUnblockedDirectorView()` and hands off smoothly to `BlockedSpring` escape.
- **Dedicated Opaque Obstacle Angles**:
  - `DetectLocalObstacle()` runs on the `150ms` watchdog using tall vertical-normal wall probes (`+135cm` / `+210cm` / `+240cm`, requiring `|ImpactNormal.Z| < 0.42` so downhill track floors and low guardrails never trigger false positives) and sustained overhead roof checks (`< 285cm` directly above and ahead/behind to filter out bridges/arches).
  - Supports **Funnel/Hopper** (steep orbital crane looking down into the open top), **Plinko** (open-face parallax sweep), and **Tunnel** (interior axial chase or exit-portal view), requiring `4` consecutive scans (`~600ms`, or `2` when already blocked) plus a `1.5s` re-entry cooldown.
  - All raycasts run strictly inside `UpdateSpringSightlineCache()` on the `150ms` watchdog; the per-frame critically-damped spring integrator (`ComputeAndStepDirectorSpringCamera`) does **zero raycasts** and updates `ARaceAutoCameraDirector` via `SeedCameraView()` + component transforms on every frame via `StepDirectorSpringFromFastTick()`.
- **Explicit Marble Focus**: Calling `FocusMarbleAtPositionSmooth`, `FocusRandomMarbleSmooth`, or `FocusMarbleByNameSmooth` hands control cleanly to smooth world-space chase tracking (showing the viewer card) and automatically switches to a random alive player if the focused marble finishes or is eliminated.

### 8.3 Internal Track-Distance Placement List

Files: [Race.h](../src/Gamemodes/Race/Race.h), [RaceTelemetry.cpp](../src/Gamemodes/Race/RaceTelemetry.cpp), [RaceCommon.cpp](../src/Gamemodes/Race/RaceCommon.cpp)

Straight-line 3D ("in-air") distance to `FinishLine` is unreliable on winding, spiral, and switchback courses. `RaceTelemetry.cpp` maintains a cached, course-aligned `InternalPlacementSnapshot` ranked by **track distance remaining**:

1. **6-Tier Route Builder (`EnsureTrackRouteBuilt`)**:
   - **Tier 1 (`RouteProvider`)**: Samples `ALapsGameState` or `ARaceAutoCameraDirector::RouteProvider` (`IRaceAutoCameraRouteProvider`).
   - **Tier 2 (`SplineActor`)**: Samples the longest live `ASplineActor::SplineComponent` (preferring `ALapsGameState::RacePositionSplineActor` on Laps maps).
   - **Tier 3 (`MapPieceChain`)**: Walks `AMapPiece::_ParentMapPiece` (with entry/exit snap chaining fallback) on Custom Map Builder / Community maps.
   - **Tier 4 (`Checkpoints`)**: Builds a polyline through ordered `ACheckpoint` actors.
   - **Tier 5 (`MapTiles`)**: Orders live non-shortcut `AMapTile` actors by `OriginalPathIndex` on Procedural Pathway Survival (auto-refreshed every `1.5s` as tiles generate).
   - **Tier 6 (`DirectFallback`)**: Falls back to 3D distance to `FinishLine` only if no track geometry exists.
2. **Orientation & Anti-Jump Projection**:
   - Automatically orients the polyline Start -> Finish against `StartPiece` / `FinishLine` and anchors finish distance to the projected finish line.
   - Tracks each marble's previous distance along the polyline (`MarbleHints`) and projects inside a local window (`[-6.5m, +32m]`, falling back to global search if perpendicular error exceeds `15m`) so vertically stacked spirals never jump layers.
   - On Laps tracks, combines remaining full laps with lap-remaining distance (guarding against start-line wrap-around on early checkpoints).
3. **Public API**:
   - `UpdateInternalPlacementList(outSnapshot, bForceRebuildRoute)` (100ms cache throttle)
   - `GetInternalPlacementList()`
   - `GetInternalTrackDistanceLeftMeters(marble, outDistanceMeters, outNormalizedProgress)`
   - `FindMarbleAtInternalPlacement(position)`
   - Automatically feeds `CollectLiveRaceSnapshot`, `PopulateRacerActorData`, `ComputeDirectorSceneMetrics`, `FocusMarbleAtPositionSmooth`, and `GetPositionFocusSummary`.

### 8.4 Live Race Telemetry & Commentary

Files: [RaceLoop.cpp](../src/Gamemodes/Race/RaceLoop.cpp), [RaceSession.cpp](../src/Gamemodes/Race/RaceSession.cpp), [RaceStateInternal.h](../src/Gamemodes/Race/RaceStateInternal.h)

- Polls `CollectLiveRaceSnapshot()` during `STAGE_Race_Game_Started` and dispatches at most one prioritized context update per sample so Neuro gets rich, timely commentary without spam:
  1. **1st place finisher** (loud milestone)
  2. **Final countdown timer started** (loud milestone)
  3. **Batched mass elimination** — strictly **silent** (`silent = true`), emitted only once **`>= 10`** unreported marbles are eliminated, waiting for an active wave to settle (`2.0s` quiet or `6.0s` max hold, or `AliveCount == 0`) with a `10s` cooldown so big obstacle wipeouts report as one large combined number.
  4. **Leader eliminated**
  5. **Final stretch alert** (leader within `35m` track distance of finish)
  6. **Confirmed lead change** (3-sample hysteresis + `6s` cooldown)
  7. **Self (Neuro) marble milestones** (finished, eliminated, took 1st, entered Top 3)
  8. **Close 1st/2nd battle** (track gap `<= 6m`, `15s` cooldown)
  9. **Smart periodic race digest** (every `>= 14s` if signature changed)
- **Procedural Pathway Survival**: `ConfigureProceduralSurvivalSoloGrace()` extends solo launch grace on survival runs, and `CaptureWinnerWidgetResultsSnapshot()` / `ExtractResultsFromListView()` cleanly capture results across both `RaceResultsListView` and `PendingResultRevealItems`.

### 8.5 Online Radio, Loading Screens & Twitch Overrides

- **Online Radio** ([RadioPlayer.h/.cpp](../src/Audio/RadioPlayer.cpp)): Uses Windows Media Foundation (`IMFMediaEngine` / `<mfmediaengine.h>`) on a background thread to stream configured HTTP/HTTPS station URLs while muting UE in-game music on the GameThread. Restores game music cleanly on `game_music` or DLL eject.
- **Loading Screen Manager** ([LoadingScreenManager.h/.cpp](../src/UI/LoadingScreenManager.cpp)): Downloads random HTTPS images from `LoadingScreenImages` on a worker thread, decodes them into a `UTexture2D` on the GameThread, and swaps the travel loading screen widgets automatically between maps.
- **Twitch Admin Overrides** ([TwitchChat.h/.cpp](../src/Integrations/TwitchChat.cpp)): Anonymous read-only WSS IRC connection (`justinfan...`) that parses `!#override_state`, `!#override_button`, and `!#override_action` exclusively from usernames listed in `AdminUsers`, sanitizing inputs before pushing to `OverrideQueue`.

---

## 9. Updating the Mod After a Game Patch

When *Marbles On Stream* receives a Steam update:

1. **Regenerate `SDK/`** matching the new game binary and replace the contents of `SDK/`.
2. **Check hardcoded native offsets** (we minimize these, preferring reflected SDK properties/functions wherever possible):
   - `kMarbleDesiredArmLengthOffset = 0x0594` in `SetFocusCameraDistance()` ([RaceCamera.cpp](../src/Gamemodes/Race/RaceCamera.cpp)) — verify it still lies between `AMarble::_TargetArmLengthZoomSpeed` and `AMarble::_TargetArmLengthLerpSpeed` in `SDK/MarblesOnStream_classes.hpp`.
3. **Check `SDK/MarblesOnStream_functions.cpp` / `UMG_functions.cpp`** compilation in Visual Studio (`Release|x64`) — ; ensure `Neuro_marbles.vcxproj` includes only the SDK `.cpp` units actually required (`Basic.cpp`, `CoreUObject_functions.cpp`, `Engine_functions.cpp`, `MarblesOnStream_functions.cpp`, `UMG_functions.cpp`, etc.).
4. **Test with `DebugWidgetInspector = 1`** in `config.txt` if any UI widget names or button hierarchies changed (left-click widgets while paused to print their live full object path to the console & log).

---

## 10. Online / Backend Integrity Guidelines

*Marbles On Stream* connects online to PlayFab and its own `MOSAPI` backend:
- Online races send `FMOSAPIRegisterRaceRequest` (which includes `MaxPlayers`) at race start and `FMOSAPIFinishRaceRequest` (which includes every participant's `UserId`, `position`, `Time`, `bEliminated`, `skinId`) at race finish for XP, season drops, and track records.
- **Do not** add features that bypass server-enforced caps (such as overriding `MaxPlayers` above PlayFab's `GameVars.MaxMarbles` limit), spoof leaderboard times, or tamper with online economy/currency APIs. Keep all modifications focused on local presentation, camera control, commentary telemetry, and fun stream interaction.

---

## 11. Debugging, Building & Contribution Checklist

### Building
1. Ensure `SDK/`, `Dependencies/OpenSSL/`, `Dependencies/IXWebSocket/`, and `json/json.hpp` are in place.
2. Open `Neuro_marbles.sln` in Visual Studio or JetBrains Rider and build **`Release | x64`**.
3. Copy `x64/Release/Neuro_marbles.dll` to `<GameDir>/MarblesOnStream/Binaries/Win64/scripts/Neuro_marbles.asi`.

### Debugging Tips
- **Logs**: Every `Logger::Printf(...)` writes to both the attached console and `Log_<timestamp>.txt` in `LogDirectory`.
- **Hotkeys**:
  - `NUM1` — Pause / resume Neuro integration at any time.
  - `END` — Cleanly unhook and eject the DLL without closing the game.
  - `Left-Click` (when `DebugWidgetInspector = 1` and bot is paused) — Logs visible UI widget hierarchy under the cursor.
- **Testing without waiting for Neuro**: Use `!#override_state`, `!#override_button`, and `!#override_action` from Twitch chat (see [Documentations/Twitch.md](./Twitch.md)).

### Pull Request Checklist
- [ ] All `SDK::UObject` access runs strictly on the UE GameThread and validates pointers with `MemoryHelpers::IsValidLiveUObject()`.
- [ ] Any new cached pointers/state are reset in `ResetCachedRacePointers()` / `ResetRaceSessionState()`.
- [ ] New actions are wired in **all** places: definition (`GameModes.h` + `RaceSession.cpp`/`ComplexActions.cpp`), registration (`ActionRegistry.cpp`), validation (`NeuroClient.cpp`), execution (`RaceActions.cpp`), and docs (`Documentations/Twitch.md`, `Readme.md`).
- [ ] New `.cpp`/`.h` files are added to both `Neuro_marbles.vcxproj` and `Neuro_marbles.vcxproj.filters`.
- [ ] All modified C++ source files are pure ASCII (`nonAscii = 0`) and build cleanly in `Release | x64` with zero errors.
