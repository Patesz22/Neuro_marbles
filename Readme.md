# Neuro Marbles On Stream
 
Neuro-sama *Marbles On Stream* game integration based on <u>[neuro-sdk](https://github.com/VedalAI/neuro-sdk)</u> using <u>[neuro-sdk-c++](https://github.com/chris-pie/neuro-sdk-websocketpp)</u>

## Main Features

- **Full Neuro SDK Game Automation** - Navigates menus, switches between Standard, Laps, and Community tracks (including map/creator search), manages lobbies, starts races, and handles post-race flow automatically.
- **Live Commentary Context** - Feeds Neuro real-time race updates (standings, close battles, gaps, finishes, batched eliminations, and race results).
- **Custom Track-Distance Ranker** - Ranks racers by actual remaining track distance along the map route rather than straight-line distance.
- **Smart Cinematic Camera** - Collision-free broadcast and chase camera with occlusion recovery and weighted smart switching that highlights battles, dense packs, climbers, recent Twitch chatters, and sabotaged marbles.
- **Interactive Race Modifiers & Controls** - Lets Neuro modify gravity, marble mass, marble size, and camera distance, and kick players (with configurable cooldowns and protected users).
- **Online Radio & Custom Loading Screens** - Streams configurable HTTP/HTTPS radio stations and supports custom HTTPS loading screen images.
- **Twitch Admin Overrides & Logging** - Includes read-only Twitch IRC `!#override_*` failsafe commands for admins.
- **Full `config.txt` customization options**.

---

## Usage and Installation
1. Download *Marbles On Stream* from Steam.
2. Run and set the game up, log in with your Twitch account.
3. Download the [latest release](https://github.com/Patesz22/Neuro_marbles/releases) from the releases page.
4. Open the game's folder:
   - *Right click the game -> Manage -> Browse local files*
   - **or** *Right click the game -> Properties -> Installed Files -> Browse*
5. Navigate to `MarblesOnStream/Binaries/Win64/`:
   - Create a **`scripts`** folder and a **`config.txt`** file here.
   - Download **`dxgi.dll`** from [Ultimate-ASI-Loader](https://github.com/ThirteenAG/Ultimate-ASI-Loader) (x64) and place it beside `scripts/` and `config.txt`.
   - Copy the downloaded **`Neuro_marbles.asi`** file into **`scripts/`**.
6. Paste the config template below into **`config.txt`** and adjust it to your setup <u>(keys and values are case-sensitive)</u>:

```ini
# ============================================
# Neuro Marbles on Stream mod configuration
# ============================================

### WebSocket Connection Settings
# These settings are only used if the "NEURO_SDK_WS_URL" env variable is empty or unset.
# 0 is false, 1 is true
WebSocketTLS1_2 = 0
WebSocketIP = 127.0.0.1
WebSocketPort = 8000

### File Logging
# Use forward slashes (/) or double backslashes (\\)
# LogDirectory = C:/Somefolder/Logs/
LogDirectory = ./logs

### Command Cooldowns (in seconds)
GravityCooldown = 60
MassCooldown = 15
KickCooldown = 1
SizeCooldown = 15
CameraDistanceCooldown = 0

### Camera Settings
# Placement group size around the currently viewed marble (selected rank +/- (size - 1), clamped to 1-1000; default: 100)
CameraPlacementGroupSize = 100
# Placement delta threshold inside the group for the short cooldown (+/- 1 to this value; default: 50)
CameraSwitchNearMaxDelta = 50
# Cooldown in ms when switching within +/- 1..50 placements inside the current group (default: 2500)
CameraSwitchNearCooldownMs = 2500
# Cooldown in ms when switching within 51..100 placements inside the current group (default: 3500)
CameraSwitchGroupCooldownMs = 3500
# Cooldown in ms when switching outside the current placement group (default: 6000)
CameraSwitchOutsideGroupCooldownMs = 6000
# Extra settle overhead in ms after a camera transition finishes before another marble switch is allowed (default: 600)
CameraSwitchTransitionOverheadMs = 600
# Duration in ms of continuous map-piece collision before initiating camera recovery (default: 5000)
CameraCollisionRecoveryMs = 5000

### Smart Weighted Camera Switching (optional, all have defaults)
# Enable/disable the smart weighted marble switching system (true/false; default: true)
CameraSmartSwitchingEnabled = true
# Weight multiplier for close battles / duels (<= 8m gap; default: 1.60)
CameraWeightBattle = 1.60
# Weight multiplier for dense marble packs (+/- 20m window & hot track buckets; default: 1.35)
CameraWeightPack = 1.35
# Weight multiplier for fast climbers / overtakers over the last 3s (default: 1.25)
CameraWeightClimber = 1.25
# Weight multiplier for viewers who recently chatted in Twitch chat (default: 1.15)
CameraWeightChatter = 1.15
# Weight multiplier for Neuro's own marble when racing (default: 1.30)
CameraWeightNeuroMarble = 1.30
# Temporary spotlight weight for marbles recently hit by set_marble_mass / set_marble_size (default: 3.20)
CameraWeightModifierSpotlight = 3.20
# Minimum dwell time in ms on the current marble before an opportunistic smart cut (default: 5000)
CameraMinDwellMs = 5000
# Target dwell time in ms over which current-marble stickiness decays to 1.0x (default: 12000)
CameraTargetDwellMs = 12000
# Score multiplier a challenger must exceed over the current marble's effective weight to switch (default: 1.35)
CameraSwitchHysteresis = 1.35
# Power-law sampling sharpness across Top-K candidates (higher = picks #1 more often; default: 1.35)
CameraSelectionTemperature = 1.35

### Twitch configs for manual override from Twitch chat in case something happens

# The username of the channel from which the bot will read the messages
TwitchChannelname = patesz_3

# Comma-separated Twitch usernames allowed to trigger !#override_* commands (case-insensitive)
AdminUsers = patesz_3,vedal987

# Comma-separated usernames protected from kick_player in addition to the active character & channel owner
ProtectedUsers = vedal987

### Online Radio Settings
# 1 = enabled (default), 0 = disabled
RadioEnabled = 1
# Playback volume for online radio streams (0.05 to 1.0)
RadioVolume = 0.10
# Cooldown in seconds between radio station switches (0 disables cooldown)
RadioCooldown = 15
# Comma-separated station presets in name|url format (direct HTTP/HTTPS audio streams such as MP3/AAC Icecast/Shoutcast; do not include '#' comments on URLs)
# Example: RadioStations = lofi|https://example.com/lofi.mp3,synthwave|https://example.com/synthwave.aac
RadioStations =

### Map / Travel Loading Screen Image Pool
# 1 = enabled (default), 0 = disabled
LoadingScreenEnabled = 1
# Comma-separated HTTPS direct image URLs (PNG/JPG/BMP/TGA)
# Example: LoadingScreenImages = https://example.com/loading1.png,https://example.com/loading2.jpg
LoadingScreenImages = https://static-cdn.jtvnw.net/jtv_user_pictures/7c8161dd-4ed9-45e3-8f59-08d9f33aa443-channel_offline_image-1920x1080.jpeg

### Debug Options
# 0 = disabled, bot starts active automatically (default); 1 = start paused with widget inspector on left-click (press NUM1 to toggle)
DebugWidgetInspector = 0
```

> **Note:** On startup, the mod checks `NEURO_SDK_WS_URL` first before reading `WebSocketTLS1_2`, `WebSocketIP`, and `WebSocketPort` from `config.txt`. All active console and file logs are written as `Log_<timestamp>.txt` inside `LogDirectory`.

---

## Documentation & Twitch Override Commands
- **Programmer's / Contributor's Guide:** See [`Documentations/DeveloperGuide.md`](./Documentations/DeveloperGuide.md) for architecture, threading & UE safety rules, subsystem deep dives, and step-by-step guides for adding actions or gamemodes.
- **Twitch Override Commands:** See [`Documentations/Twitch.md`](./Documentations/Twitch.md) for the full list of `!#override_state`, `!#override_button`, and `!#override_action` commands, stage IDs, payloads, and examples.

---

## Building from Source

### Requirements
- **Windows x64** and Windows SDK
- **Dependencies:** 
  - OpenSSL headers/static libs under `Dependencies/OpenSSL/`
  - json.hpp in `json/json.hpp`

### Build Steps
1. Clone the repository and generate/place the game's `SDK/` dump files at the repository root.
2. Open and build `Neuro_marbles.sln` 

3. The compiled DLL (`x64\Release\Neuro_marbles.dll`) can be deployed directly as `scripts\Neuro_marbles.asi`.

---

## Project Structure

```text
src/
  Audio/          Online radio streaming and in-game music muting (RadioPlayer)
  Core/           Entry point, config loader, logging, GameState, Win32 frame-synced GameThreadHook, utils
  Gamemodes/
    Menu/         Menu navigation, track category switching, community map search
    Race/         Race actions, broadcast camera, controls, loop, session state, track-distance telemetry
    Royale/       Royale mode scaffolding
  Integrations/   Read-only Twitch IRC client for admin !#override_* commands
  Neuro/          Neuro WebSocket client, action schemas (ComplexActions), stage ActionRegistry
  UI/             Custom HTTPS loading screen image injection (LoadingScreenManager)
```

---

## Acknowledgements

* **[neuro-sdk](https://github.com/VedalAI/neuro-sdk) by Vedal987**, under MIT License
* **A rewrite of [neuro-sdk-websocketpp](https://github.com/chris-pie/neuro-sdk-websocketpp) by chris-pie** under MIT License, using IXWebSocket for support of newer OpenSSL versions
* **[IXWebSocket](https://github.com/machinezone/IXWebSocket) by machinezone**, under BSD 3-Clause License
* **[nlohmann/json](https://github.com/nlohmann/json) by nlohmann**, under MIT License

---

## License

[MIT License](LICENSE)

---

## Todo

- [ ] more gamemodes
- [x] ~~Organize project files~~ (`src/Core`, `src/Neuro`, `src/Gamemodes`, `src/Audio`, `src/Integrations`, `src/UI`)
- [x] ~~support for community maps~~ (and laps maps + Procedural Pathway Survival)
- [x] ~~change "force action menu navigation" to normal action based~~
- [x] ~~send neuro context on race results (finished, DNF) - without context flooding (top 10 sent)~~
- [x] ~~make broadcast camera default on race start with dynamic rotation, transparent-aware occlusion recovery, and dedicated opaque obstacle angles~~
- [x] ~~player focus actions (`race_focus_random_player`, `race_focus_player`)~~
- [x] ~~internal placement list ranked by remaining track distance (not straight-line in-air distance)~~
- [x] ~~action for "exit to main menu" after results~~
- [x] ~~action for "next random race" after results~~
- [ ] make the code "neuro proof"
- [x] ~~send context on what's happening in game, so neuro can sort of "commentate"~~
- [x] ~~increase the frequency of neuro getting context on alive/dead/finished players (with batched `>=10` silent elimination updates and anti-flood cooldowns)~~
- [ ] add modifier actions
  - [x] ~~I've seen a SetGravity function eg.~~
  - [x] ~~SetMassInKgs~~
  - [x] ~~SetMarbleSize~~
  - [x] ~~Set camera distance (`set_camera_distance`)~~
  - [ ] Investigate UCheatManager class
  - [ ] GodMode
  - [ ] BoostMarble
  - [ ] DestroyMarble

- [x] ~~action for kicking player(s) + send neuro context on joined players (action)~~
- [x] ~~add config file support~~
- [x] ~~online radio streaming (`set_radio_station`)~~
- [ ] increase the lobby size
  * PlayFab `GameVars.MaxMarbles` caps online races at 1000, and `MOSAPI` sends `MaxPlayers` on `RegisterRace` plus all `PlayerResults` on `FinishRace`, so overriding it in memory would be detectable server-side (high ban risk)
  * maybe ask the devs to allow us to use lobbies with more players
- [x] ~~Add twitch chat manual override for specific user~~
- [x] ~~Add console and file logging~~
- [x] ~~Add automated E2E testing harness~~

