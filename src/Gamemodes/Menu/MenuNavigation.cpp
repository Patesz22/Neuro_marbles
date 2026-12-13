#include "Gamemodes/Menu/MenuInternal.h"
#include "Core/Common.h"
#include "Core/Utils.h"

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
	using namespace Internal;

	namespace
	{
		bool IsValidLiveObject(const SDK::UObject* Obj)
		{
			return MemoryHelpers::IsValidLiveUObject(Obj);
		}
	}

	bool ClickGenericButton(const std::string& buttonName, bool bBailOutInstantly)
	{
		if (!SDK::UObject::GObjects)
			return false;

		SDK::UClass* defaultBtnClass = SDK::UW_MOSButton_Default_C::StaticClass();
		SDK::UClass* smallBtnClass = SDK::UW_MOSButton_Small_C::StaticClass();
		SDK::UClass* backBtnClass = SDK::UW_MOSButton_Back_C::StaticClass();
		if (!defaultBtnClass && !smallBtnClass && !backBtnClass)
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
			if (!IsValidLiveObject(Obj))
				continue;

			// Handle Default Menu Buttons
			if (defaultBtnClass && Obj->IsA(defaultBtnClass))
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
			else if (smallBtnClass && Obj->IsA(smallBtnClass))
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
			else if (backBtnClass && Obj->IsA(backBtnClass))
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

		SDK::UClass* selectorClass = SDK::UW_UserFacingExperienceSelector_C::StaticClass();
		SDK::UClass* expDescClass = SDK::UMOSUserFacingExperienceDescription::StaticClass();
		if (!selectorClass || !expDescClass)
			return false;

		SDK::UMOSUserFacingExperienceDescription* TargetData = nullptr;
		SDK::UW_UserFacingExperienceSelector_C* SelectorMenu = nullptr;

		const int initialCount = SDK::UObject::GObjects->Num();
		for (int i = initialCount - 1; i >= 0; --i)
		{
			if (i >= SDK::UObject::GObjects->Num())
				break;

			SDK::UObject* Obj = SDK::UObject::GObjects->GetByIndex(i);
			if (!IsValidLiveObject(Obj))
				continue;

			if (Obj->IsA(selectorClass))
			{
				SDK::UUserWidget* WidgetObj = static_cast<SDK::UUserWidget*>(Obj);
				if (WidgetObj->IsVisible() && Obj->GetFullName().find("Transient") != std::string::npos)
				{
					SelectorMenu = static_cast<SDK::UW_UserFacingExperienceSelector_C*>(Obj);
					break; // Found the active menu container!
				}
			}
		}

		if (!SelectorMenu)
			return false;

		// Find the Data Asset (Scan FORWARDS because Data Assets are persistent, not Transient)
		const int forwardCount = SDK::UObject::GObjects->Num();
		for (int i = 0; i < forwardCount; ++i)
		{
			if (i >= SDK::UObject::GObjects->Num())
				break;

			SDK::UObject* Obj = SDK::UObject::GObjects->GetByIndex(i);
			if (!IsValidLiveObject(Obj))
				continue;

			if (Obj->IsA(expDescClass))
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

	int GetMaxLobbySize()
	{
		if (!SDK::UObject::GObjects)
			return -1;

		SDK::UClass* raceMenuClass = SDK::UW_RaceUserFacingExperience_C::StaticClass();
		if (!raceMenuClass)
			return -1;

		SDK::UW_RaceUserFacingExperience_C* ActiveRaceMenu = nullptr;

		// Sweep BACKWARDS to find the ACTIVE Race Menu widget
		const int initialCount = SDK::UObject::GObjects->Num();
		for (int i = initialCount - 1; i >= 0; --i)
		{
			if (i >= SDK::UObject::GObjects->Num())
				break;

			SDK::UObject* Obj = SDK::UObject::GObjects->GetByIndex(i);
			if (!IsValidLiveObject(Obj))
				continue;

			if (Obj->IsA(raceMenuClass))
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

	bool IsMainMenuWorldActive()
	{
		SDK::UWorld* World = SDK::UWorld::GetWorld();
		int32_t d = 0;
		float df = 0.0f;
		if (!World || !MemoryHelpers::SafeRead4Bytes(reinterpret_cast<uintptr_t>(World), &d, &df))
			return false;

		SDK::AGameModeBase* GM = World->AuthorityGameMode;
		if (!IsValidLiveObject(GM))
			return false;

		SDK::UClass* raceModeClass = SDK::AMarbleRaceGameMode::StaticClass();
		if (raceModeClass && GM->IsA(raceModeClass))
			return false;

		return true;
	}

	bool IsRaceMapSelectionActive()
	{
		if (!IsMainMenuWorldActive())
			return false;

		return FindActiveRaceMapListWidget() != nullptr;
	}

	bool IsExperienceSelectorActive()
	{
		if (!IsMainMenuWorldActive() || !SDK::UObject::GObjects)
			return false;

		SDK::UClass* selectorClass = SDK::UW_UserFacingExperienceSelector_C::StaticClass();
		if (!selectorClass)
			return false;

		const int initialCount = SDK::UObject::GObjects->Num();
		for (int i = initialCount - 1; i >= 0; --i)
		{
			if (i >= SDK::UObject::GObjects->Num())
				break;

			SDK::UObject* Obj = SDK::UObject::GObjects->GetByIndex(i);
			if (!IsValidLiveObject(Obj) || !Obj->IsA(selectorClass))
				continue;

			auto* WidgetObj = static_cast<SDK::UUserWidget*>(Obj);
			if (WidgetObj->IsVisible() && Obj->GetFullName().find("Transient") != std::string::npos)
			{
				return true;
			}
		}

		return false;
	}
}
