# Twitch Chat Override Commands

This mod connects read-only to Twitch IRC (`wss://irc-ws.chat.twitch.tv:443`) to let authorized admins manually recover or control the integration directly from Twitch chat if Neuro gets stuck or desynced.

---

## Prerequisites & Configuration

Configure the Twitch settings in `MarblesOnStream/Binaries/Win64/config.txt`:

```ini
# The username of the channel from which the bot will read the messages
TwitchChannelname = patesz_3

# Comma-separated Twitch usernames allowed to trigger !#override_* commands (case-insensitive)
AdminUsers = patesz_3,vedal987
```

**Requirements for commands to run:**
1. The sender's Twitch username must be listed in `AdminUsers` (if `AdminUsers` is empty, all Twitch override commands are ignored).
2. The command must be sent in the configured `TwitchChannelname` chat.
3. The Neuro integration must be active.

**Input safety rules:**
- State IDs, button names, and action names are sanitized to alphanumeric characters and underscores (`[A-Za-z0-9_]`) and capped at 64 characters.
- Optional JSON arguments for `!#override_action` must be a valid JSON object (`{...}`) of at most 512 bytes.

---

## Command Reference

### 1. `!#override_state <state_id>`

Forces the mod's internal state machine (`ENeuroState`) to the specified stage (`0`–`8`). On the next idle tick, the mod automatically unregisters the previous stage's actions and registers the actions for the new stage.

**Use-case:**
- Recovering when the mod's state falls out of sync with the screen currently shown in-game (for example, if someone clicked a menu manually or a transition was missed).
- Jumping directly to a specific stage while testing.

**Valid State IDs:**

| ID | Enum Name | Screen / Stage |
|---:|---|---|
| `0` | `STAGE_Welcome_Continue` | Title / promo continue screen |
| `1` | `STAGE_Gamemode_Select` | Gamemode selection screen |
| `2` | `STAGE_Race_Map_Select` | Race track selection screen |
| `3` | `STAGE_Race_Lobby_Start` | Pre-lobby screen after map selection |
| `4` | `STAGE_Race_Game_Joining` | Race map loaded, waiting to join |
| `5` | `STAGE_Race_Game_Waiting` | Joined lobby, waiting for players / race start |
| `6` | `STAGE_Race_Game_Started` | Active race in progress |
| `7` | `STAGE_Race_Game_Finished` | Race finished, transitioning to results |
| `8` | `STAGE_Race_Game_At_Results` | Results screen |

**Examples:**
```text
!#override_state 5
!#override_state 2
```

---

### 2. `!#override_button <button_name>`

Searches active `UW_MOSButton_Small_C` widgets inside `RaceFormWidget` whose full Unreal object name contains `<button_name>` and triggers press, click, and release events on the UE GameThread.

**Use-case:**
- Manually clicking an in-game Race UI button (such as `JoinButton` or `StartButton`) if Neuro refuses or fails to press it, without directly altering the state machine.

**Known Race Button Names:**
- `JoinButton` — Joins the marble race lobby.
- `StartButton` — Starts the marble race from the waiting lobby.

**Examples:**
```text
!#override_button JoinButton
!#override_button StartButton
```

---

### 3. `!#override_action <action_name> [json_object]`

Queues an integration action directly for the active gamemode handler (`Mode_Menu::ProcessAction` or `Mode_Race::ProcessAction`) on the UE GameThread, as if Neuro triggered it (no `action/result` packet is sent back to Neuro).

> **Important notes:**
> - With the exception of `menu_go_back`, the action must match the mod's current `ENeuroState` (use `!#override_state` first if needed).
> - Because `!#override_action` queues directly for execution, it bypasses Neuro's WebSocket-layer cooldowns and `ProtectedUsers` checks.
> - Focus actions (`race_focus_*`), camera distance (`set_camera_distance`), and race modifier actions (`set_global_gravity`, `set_marble_mass`, `set_marble_size`) still enforce the 11-second race-start countdown guard.

**Use-case:**
- Manually triggering menu progression, camera focus, marble modifiers, or player kicks on Neuro's behalf, or testing actions with custom JSON payloads from chat.

#### Available Actions by Stage

**Menu & Navigation**
| Action | Stage | Parameters | Description |
|---|---|---|---|
| `click_welcome_continue` | `0` | *(none)* | Clicks Continue on the promo/welcome screen and advances to stage `1`. |
| `select_race_mode` | `1` | *(none)* | Selects Race mode and advances to stage `2`. |
| `randomize_race_map` | `2` | *(none)* | Picks a random track from the currently selected category (`standard`, `laps`, or `community`) and advances to stage `3`. |
| `switch_race_category` | `2` | `{"category": "standard"\|"laps"\|"community"}` | Switches the race track category tab on the map selection screen (stays on stage `2`). |
| `search_community_maps` | `2` | `{"query": "<string>"}` | Filters loaded community maps by name/creator or searches creators online while on the `community` tab (pass `""` to reset to Latest maps). |
| `select_community_map_index` | `2` | `{"index": <int>}` | Selects and clicks a community map by 1-based index (`1`–`19`), registered only after searching with fewer than 20 results; advances to stage `3`. |
| `select_community_map` | `2` | `{"map_name": "<string>"}` | *(Override/legacy)* Selects a community map matching `map_name` from the current `community` list and advances to stage `3`. |
| `race_start_lobby` | `3` | *(none)* | Opens the race lobby and advances to stage `4`. |
| `menu_go_back` | `2`, `3` | *(none)* | Clicks the Back button and returns to stage `1`. |

**Lobby & Waiting**
| Action | Stage | Parameters | Description |
|---|---|---|---|
| `race_join_game` | `4` | *(none)* | Clicks Join once the map finishes loading and advances to stage `5`. |
| `race_start_game` | `5` | *(none)* | Clicks Start, begins the 10s commentary / 11s race-start action cooldowns, and advances to stage `6`. |
| `get_joined_players` | `5` | `{"amount": <int>}` *(optional, defaults to `10`)* | Fetches joined player names and sends them to Neuro as context. |
| `kick_player` | `5` | `{"username": "<string>"}` | Kicks the specified player from the current race lobby. |

**Active Race**
| Action | Stage | Parameters | Description |
|---|---|---|---|
| `race_focus_first_place` | `6` | *(none)* | Focuses camera on 1st place (available after the 11s start countdown). |
| `race_focus_second_place` | `6` | *(none)* | Focuses camera on 2nd place (available after the 11s start countdown). |
| `race_focus_third_place` | `6` | *(none)* | Focuses camera on 3rd place (available after the 11s start countdown). |
| `race_focus_random_player` | `6` | *(none)* | Focuses camera on a random active player (available after the 11s start countdown). |
| `race_focus_player` | `6` | `{"username": "<string>"}` | Focuses camera on the specified player if they are active in the race (available after the 11s start countdown). |
| `set_camera_distance` | `6` | `{"distance": <number>}` | Sets the camera distance (`150`–`6000`, `1500` default) from the focused marble / free camera (available after the 11s start countdown). |
| `set_global_gravity` | `6` | `{"amount": <number>, "duration": <int>}` | Changes global gravity (`-3920` default) for `duration` seconds (available after the 11s start countdown). |
| `set_marble_mass` | `6` | `{"username": "<string>", "amount": <number>}` | Sets a marble's mass in kg (`37.88` default) for 15 seconds (available after the 11s start countdown). |
| `set_marble_size` | `6` | `{"username": "<string>", "amount": <number>}` | Sets a marble's scale multiplier (`1.0` default) for 20 seconds (available after the 11s start countdown). |

**Results Screen**
| Action | Stage | Parameters | Description |
|---|---|---|---|
| `result_next_random_map` | `8` | *(none)* | Starts another random race and advances to stage `4`. |
| `result_exit_race_menu` | `8` | *(none)* | Returns to race map selection (`2`). |

**Audio / Radio (Cross-Stage)**
| Action | Stage | Parameters | Description |
|---|---|---|---|
| `set_radio_station` | `1`–`6`, `8` | `{"station": "<preset>\|game_music"}` | Switches background audio to a configured `RadioStations` preset (muting UE in-game music) or `"game_music"` to restore the game's soundtrack. Note: in stage `6`, enforces the 11-second race-start countdown guard. |

**Examples:**
```text
!#override_action click_welcome_continue
!#override_action randomize_race_map
!#override_action switch_race_category {"category":"laps"}
!#override_action switch_race_category {"category":"community"}
!#override_action search_community_maps {"query":"space"}
!#override_action search_community_maps {"query":""}
!#override_action select_community_map_index {"index":1}
!#override_action select_community_map {"map_name":"Space Track"}
!#override_action get_joined_players {"amount":15}
!#override_action kick_player {"username":"SomeViewer"}
!#override_action race_focus_first_place
!#override_action race_focus_random_player
!#override_action race_focus_player {"username":"SomeViewer"}
!#override_action set_camera_distance {"distance":400}
!#override_action set_global_gravity {"amount":-100,"duration":3}
!#override_action set_marble_mass {"username":"SomeViewer","amount":80}
!#override_action set_marble_size {"username":"SomeViewer","amount":2.5}
!#override_action set_radio_station {"station":"lofi"}
!#override_action set_radio_station {"station":"game_music"}
!#override_action result_next_random_map
```
