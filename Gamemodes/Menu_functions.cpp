#include "../main.h"
#include "Menu.h"

/* Indexes for gamemode selection
0: Race
1: Grand Prix
2: Royale
3: Tilted
4: Marble Up
5: Bloop
6: Build
7: Dust
*/

namespace Mode_Menu
{

	bool ClickGenericButton(const std::string& buttonName, bool bBailOutInstantly)
	{
		if (!SDK::UObject::GObjects)
			return false;

		const int initialObjectCount = SDK::UObject::GObjects->Num();

		for (int i = initialObjectCount - 1; i >= 0; --i)
		{
			if (i >= SDK::UObject::GObjects->Num())
			{
				Logger::Printf("[WARNING] Memory shifted! <<\n");
				break;
			}

			SDK::UObject* Obj = SDK::UObject::GObjects->GetByIndex(i);
			int32_t d = 0; float df = 0.0f;
			if (!Obj || !MemoryHelpers::SafeRead4Bytes(reinterpret_cast<uintptr_t>(Obj), &d, &df) || Obj->IsDefaultObject())
				continue;

			// Handle Default Menu Buttons
			if (Obj->IsA(SDK::UW_MOSButton_Default_C::StaticClass()))
			{
				std::string fullName = Obj->GetFullName();

				if (fullName.find("Transient") != std::string::npos &&
					fullName.find(buttonName) != std::string::npos)
				{
					SDK::UW_MOSButton_Default_C* DefBtn = static_cast<SDK::UW_MOSButton_Default_C*>(Obj);

					if (!DefBtn->IsVisible())
					{
						Logger::Printf("[DEBUG] Ignored hidden button: %s <<\n", fullName.c_str());
						continue; // Skip to the next object
					}

					Logger::Printf("[DEBUG] Clicking VISIBLE button: %s <<\n", fullName.c_str());

					if (bBailOutInstantly)
					{
						DefBtn->HandleButtonClicked();
					}
					else
					{
						// Call the Blueprint events if they exist, to ensure proper state logic triggers
						DefBtn->BP_OnPressed();
						DefBtn->HandleButtonPressed();
						DefBtn->HandleButtonClicked();
						DefBtn->BP_OnReleased();
						DefBtn->HandleButtonReleased();
					}

					// We found the real one and clicked it. Stop looking!
					return true;
				}
			}
			// Handle Small Menu Buttons
			else if (Obj->IsA(SDK::UW_MOSButton_Small_C::StaticClass()))
			{
				std::string fullName = Obj->GetFullName();

				if (fullName.find("Transient") != std::string::npos &&
					fullName.find(buttonName) != std::string::npos)
				{
					SDK::UW_MOSButton_Small_C* SmallBtn = static_cast<SDK::UW_MOSButton_Small_C*>(Obj);

					if (!SmallBtn->IsVisible())
					{
						Logger::Printf("[DEBUG] Ignored hidden button: %s <<\n", fullName.c_str());
						continue; // Skip to the next object
					}

					Logger::Printf("[DEBUG] Clicking VISIBLE button: %s <<\n", fullName.c_str());

					if (bBailOutInstantly)
					{
						SmallBtn->HandleButtonClicked();
					}
					else
					{
						SmallBtn->BP_OnPressed();
						SmallBtn->HandleButtonPressed();
						SmallBtn->HandleButtonClicked();
						SmallBtn->BP_OnReleased();
						SmallBtn->HandleButtonReleased();
					}

					return true;
				}
			}
			// Handle Back Menu Buttons
			else if (Obj->IsA(SDK::UW_MOSButton_Back_C::StaticClass()))
			{
				std::string fullName = Obj->GetFullName();

				if (fullName.find("Transient") != std::string::npos)
				{
					SDK::UW_MOSButton_Back_C* BackBtn = static_cast<SDK::UW_MOSButton_Back_C*>(Obj);

					if (!BackBtn->IsVisible())
					{
						Logger::Printf("[DEBUG] Ignored hidden Back button: %s <<\n", fullName.c_str());
						continue;
					}

					Logger::Printf("[DEBUG] Clicking VISIBLE Back button: %s <<\n", fullName.c_str());

					if (bBailOutInstantly)
					{
						BackBtn->HandleButtonClicked();
					}
					else
					{
						BackBtn->BP_OnPressed();
						BackBtn->HandleButtonPressed();
						BackBtn->HandleButtonClicked();
						BackBtn->BP_OnReleased();
						BackBtn->HandleButtonReleased();
					}
					return true;
				}
			}
		}

		return false; // no visible button was found
	}


	bool SelectExperienceCard(const std::string& targetModeName)
	{
		if (!SDK::UObject::GObjects)
			return false;

		SDK::UMOSUserFacingExperienceDescription* TargetData = nullptr;
		SDK::UW_UserFacingExperienceSelector_C* SelectorMenu = nullptr;

		const int initialCount = SDK::UObject::GObjects->Num();
		for (int i = initialCount - 1; i >= 0; --i)
		{
			if (i >= SDK::UObject::GObjects->Num())
				break;

			SDK::UObject* Obj = SDK::UObject::GObjects->GetByIndex(i);
			int32_t d = 0; float df = 0.0f;
			if (!Obj || !MemoryHelpers::SafeRead4Bytes(reinterpret_cast<uintptr_t>(Obj), &d, &df) || Obj->IsDefaultObject())
				continue;

			if (Obj->IsA(SDK::UW_UserFacingExperienceSelector_C::StaticClass()))
			{
				SDK::UUserWidget* WidgetObj = static_cast<SDK::UUserWidget*>(Obj);
				if (WidgetObj->IsVisible() && Obj->GetFullName().find("Transient") != std::string::npos)
				{
					SelectorMenu = static_cast<SDK::UW_UserFacingExperienceSelector_C*>(Obj);
					break; // Found the active menu container!
				}
			}
		}

		// Find the Data Asset (Scan FORWARDS because Data Assets are persistent, not Transient)
		const int forwardCount = SDK::UObject::GObjects->Num();
		for (int i = 0; i < forwardCount; ++i)
		{
			if (i >= SDK::UObject::GObjects->Num())
				break;

			SDK::UObject* Obj = SDK::UObject::GObjects->GetByIndex(i);
			int32_t d = 0; float df = 0.0f;
			if (!Obj || !MemoryHelpers::SafeRead4Bytes(reinterpret_cast<uintptr_t>(Obj), &d, &df) || Obj->IsDefaultObject())
				continue;

			if (Obj->IsA(SDK::UMOSUserFacingExperienceDescription::StaticClass()))
			{
				std::string objName = Obj->GetName();

				// Check if the internal data name contains "Race"
				if (objName.find(targetModeName) != std::string::npos)
				{
					Logger::Printf("[STAGE 2] Locked onto Data Asset: %s <<\n", objName.c_str());
					TargetData = static_cast<SDK::UMOSUserFacingExperienceDescription*>(Obj);
					break; // Found the data!
				}
			}
		}

		// Native Engine Event!
		if (TargetData && SelectorMenu)
		{
			Logger::Printf("[STAGE 2] Firing the literal UI Mouse-Click Event! <<\n");

			// Holy function name
			SelectorMenu->BndEvt__W_UserFacingExperienceSelector_ExperienceDescriptionsListView_K2Node_ComponentBoundEvent_0_SimpleListItemEventDynamic__DelegateSignature(TargetData);

			return true;
		}

		return false;
	}


	std::string ClickRandomizeButton()
	{
		if (!SDK::UObject::GObjects)
			return "";

		SDK::UW_MOSButton_Default_C* ActiveRandomButton = nullptr;
		SDK::UW_RaceExperienceMapList_C* ActiveMapListWidget = nullptr;
		std::string mapName = "Unknown Map";

		const int initialObjectCount = SDK::UObject::GObjects->Num();
		for (int i = initialObjectCount - 1; i >= 0; --i)
		{
			if (i >= SDK::UObject::GObjects->Num())
				break;

			SDK::UObject* Obj = SDK::UObject::GObjects->GetByIndex(i);
			int32_t d = 0; float df = 0.0f;
			if (!Obj || !MemoryHelpers::SafeRead4Bytes(reinterpret_cast<uintptr_t>(Obj), &d, &df) || Obj->IsDefaultObject())
				continue;

			// Check cheap IsA() before calling GetFullName()
			if (!ActiveMapListWidget && Obj->IsA(SDK::UW_RaceExperienceMapList_C::StaticClass()))
			{
				SDK::UW_RaceExperienceMapList_C* MapListWidget = static_cast<SDK::UW_RaceExperienceMapList_C*>(Obj);
				if (MapListWidget->IsVisible() && Obj->GetFullName().find("Transient") != std::string::npos)
				{
					ActiveMapListWidget = MapListWidget;

					int32_t bd = 0; float bdf = 0.0f;
					if (!ActiveRandomButton &&
						MapListWidget->RandomButton &&
						MemoryHelpers::SafeRead4Bytes(reinterpret_cast<uintptr_t>(MapListWidget->RandomButton), &bd, &bdf) &&
						MapListWidget->RandomButton->IsVisible())
					{
						ActiveRandomButton = MapListWidget->RandomButton;
					}
				}
			}

			// Fallback: grab the Random Button by class + name
			if (!ActiveRandomButton && Obj->IsA(SDK::UW_MOSButton_Default_C::StaticClass()))
			{
				SDK::UW_MOSButton_Default_C* Btn = static_cast<SDK::UW_MOSButton_Default_C*>(Obj);
				if (Btn->IsVisible())
				{
					std::string fullName = Obj->GetFullName();
					if (fullName.find("Transient") != std::string::npos &&
						fullName.find("RandomButton") != std::string::npos)
					{
						ActiveRandomButton = Btn;
					}
				}
			}

			// Stop looping if we found both!
			if (ActiveRandomButton && ActiveMapListWidget)
				break;
		}

		if (!ActiveRandomButton)
		{
			Logger::Printf("[ERROR] Could not find VISIBLE Random Button! <<\n");
			return "";
		}

		// Scramble the Blueprint seed
		srand((unsigned int)time(NULL));
		int randomChurn = (rand() % 50) + 15;
		SDK::UKismetMathLibrary* MathLib = SDK::UKismetMathLibrary::GetDefaultObj();

		if (MathLib)
		{
			for (int i = 0; i < randomChurn; i++)
			{
				MathLib->RandomFloat();
			}
		}

		// Fire the click events
		ActiveRandomButton->BP_OnPressed();
		ActiveRandomButton->HandleButtonPressed();
		ActiveRandomButton->HandleButtonClicked();
		ActiveRandomButton->BP_OnReleased();
		ActiveRandomButton->HandleButtonReleased();

		if (ActiveMapListWidget)
		{
			static SDK::UFunction* GetMapFunc = nullptr;
			int32_t fnD = 0; float fnDf = 0.0f;
			if (!GetMapFunc ||
				!MemoryHelpers::SafeRead4Bytes(reinterpret_cast<uintptr_t>(GetMapFunc), &fnD, &fnDf) ||
				!GetMapFunc->IsA(SDK::UFunction::StaticClass()))
			{
				GetMapFunc = SDK::UObject::FindObject<SDK::UFunction>("Function W_RaceExperienceMapList.W_RaceExperienceMapList_C.GetSelectedStudioMap");
			}

			if (GetMapFunc)
			{
				struct
				{
					SDK::UObject* SelectedMap;
				} Params = { nullptr };

				ActiveMapListWidget->ProcessEvent(GetMapFunc, &Params);

				if (Params.SelectedMap && MemoryHelpers::SafeRead4Bytes(reinterpret_cast<uintptr_t>(Params.SelectedMap), &fnD, &fnDf))
				{
					SDK::UMOSUserFacingExperienceDefinition* MapDef = static_cast<SDK::UMOSUserFacingExperienceDefinition*>(Params.SelectedMap);
					mapName = MapDef->TileTitle.ToString();
					Logger::Printf("[DEBUG] Successfully extracted map name!\n");
				}
			}
		}

		Logger::Printf("[STAGE 3] Selected Map: %s <<\n", mapName.c_str());

		return mapName;
	}



	int GetMaxLobbySize()
	{
		if (!SDK::UObject::GObjects)
			return -1;

		SDK::UW_RaceUserFacingExperience_C* ActiveRaceMenu = nullptr;

		// Sweep BACKWARDS to find the ACTIVE Race Menu widget
		const int initialCount = SDK::UObject::GObjects->Num();
		for (int i = initialCount - 1; i >= 0; --i)
		{
			if (i >= SDK::UObject::GObjects->Num())
				break;

			SDK::UObject* Obj = SDK::UObject::GObjects->GetByIndex(i);

			int32_t d = 0; float df = 0.0f;
			if (!Obj || !MemoryHelpers::SafeRead4Bytes(reinterpret_cast<uintptr_t>(Obj), &d, &df)) continue;

			if (!Obj->IsDefaultObject() && Obj->IsA(SDK::UW_RaceUserFacingExperience_C::StaticClass()))
			{
				SDK::UUserWidget* WidgetObj = static_cast<SDK::UUserWidget*>(Obj);
				// Ensure it's in the Transient package (meaning it is actively on screen)
				if (WidgetObj && WidgetObj->IsVisible() && Obj->GetFullName().find("Transient") != std::string::npos)
				{
					ActiveRaceMenu = static_cast<SDK::UW_RaceUserFacingExperience_C*>(Obj);
					break;
				}
			}
		}

		// Call the built-in SDK function!
		if (ActiveRaceMenu)
		{
			// This natively executes the logic the game developers wrote 
			// to determine the lobby size, 100% immune to offset changes!
			int32_t maxPlayers = ActiveRaceMenu->GetMaxPlayers();

			Logger::Printf("[DEBUG] Active Race Menu found -> MaxPlayers: %d\n", maxPlayers);
			return maxPlayers;
		}

		Logger::Printf("[!] Could not find the active Race Menu widget in memory.\n");
		return -1;
	}


}