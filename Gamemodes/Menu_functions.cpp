#include "../main.h"
#include "../misc.h"
#include "Menu.h"
#include <algorithm>
#include <cctype>
#include <random>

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
	namespace
	{
		std::string ToLowerAscii(std::string s)
		{
			for (char& ch : s)
			{
				ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
			}
			return s;
		}

		bool IsValidLiveObject(const SDK::UObject* Obj)
		{
			return MemoryHelpers::IsValidLiveUObject(Obj);
		}

		SDK::UFunction* FindCachedUFunction(SDK::UFunction*& cachedFunc, const char* fullFuncName)
		{
			if (!IsValidLiveObject(cachedFunc) ||
				!cachedFunc->IsA(SDK::UFunction::StaticClass()))
			{
				cachedFunc = SDK::UObject::FindObject<SDK::UFunction>(fullFuncName);
			}
			return cachedFunc;
		}

		SDK::ERaceExperienceMapListRaceType ToUeRaceType(ERaceMapCategory category)
		{
			switch (category)
			{
			case ERaceMapCategory::Laps:
				return SDK::ERaceExperienceMapListRaceType::Laps;
			case ERaceMapCategory::Community:
				return SDK::ERaceExperienceMapListRaceType::Community;
			case ERaceMapCategory::Standard:
			default:
				return SDK::ERaceExperienceMapListRaceType::Standard;
			}
		}

		SDK::UW_RaceExperienceMapList_C* FindActiveRaceMapListWidget()
		{
			if (!SDK::UObject::GObjects)
				return nullptr;

			SDK::UClass* mapListClass = SDK::UW_RaceExperienceMapList_C::StaticClass();
			if (!mapListClass)
				return nullptr;

			const int initialObjectCount = SDK::UObject::GObjects->Num();
			for (int i = initialObjectCount - 1; i >= 0; --i)
			{
				if (i >= SDK::UObject::GObjects->Num())
					break;

				SDK::UObject* Obj = SDK::UObject::GObjects->GetByIndex(i);
				if (!IsValidLiveObject(Obj) || !Obj->IsA(mapListClass))
					continue;

				auto* MapListWidget = static_cast<SDK::UW_RaceExperienceMapList_C*>(Obj);
				if (MapListWidget->IsVisible() && Obj->GetFullName().find("Transient") != std::string::npos)
				{
					return MapListWidget;
				}
			}

			return nullptr;
		}

		SDK::UW_MOSButton_Default_C* FindVisibleRandomButton(SDK::UW_RaceExperienceMapList_C* ActiveMapListWidget)
		{
			if (ActiveMapListWidget &&
				IsValidLiveObject(ActiveMapListWidget->RandomButton) &&
				ActiveMapListWidget->RandomButton->IsVisible())
			{
				return ActiveMapListWidget->RandomButton;
			}

			if (!SDK::UObject::GObjects)
				return nullptr;

			SDK::UClass* defaultBtnClass = SDK::UW_MOSButton_Default_C::StaticClass();
			if (!defaultBtnClass)
				return nullptr;

			const int initialObjectCount = SDK::UObject::GObjects->Num();
			for (int i = initialObjectCount - 1; i >= 0; --i)
			{
				if (i >= SDK::UObject::GObjects->Num())
					break;

				SDK::UObject* Obj = SDK::UObject::GObjects->GetByIndex(i);
				if (!IsValidLiveObject(Obj) || !Obj->IsA(defaultBtnClass))
					continue;

				auto* Btn = static_cast<SDK::UW_MOSButton_Default_C*>(Obj);
				if (Btn->IsVisible())
				{
					const std::string fullName = Obj->GetFullName();
					if (fullName.find("Transient") != std::string::npos &&
						fullName.find("RandomButton") != std::string::npos)
					{
						return Btn;
					}
				}
			}

			return nullptr;
		}

		bool TryGetSelectedRaceType(SDK::UW_RaceExperienceMapList_C* MapListWidget, SDK::ERaceExperienceMapListRaceType& outType)
		{
			if (!IsValidLiveObject(MapListWidget))
				return false;

			static SDK::UFunction* GetRaceTypeFunc = nullptr;
			if (!FindCachedUFunction(GetRaceTypeFunc, "Function W_RaceExperienceMapList.W_RaceExperienceMapList_C.GetSelectedRaceType"))
				return false;

			struct
			{
				SDK::ERaceExperienceMapListRaceType RaceType;
			} Params{ SDK::ERaceExperienceMapListRaceType::Standard };

			MapListWidget->ProcessEvent(GetRaceTypeFunc, &Params);
			outType = Params.RaceType;
			return true;
		}

		bool TryResolveRaceTypeTabId(SDK::UCommonTabListWidgetBase* RaceTypeTabs, ERaceMapCategory targetCategory, SDK::FName& outTabId)
		{
			if (!IsValidLiveObject(RaceTypeTabs))
				return false;

			const std::string targetLower = RaceMapCategoryToString(targetCategory);

			// Primary: inspect UMOSTabListWidgetBase::PreregisteredTabInfoArray for matching label or TabId
			if (RaceTypeTabs->IsA(SDK::UMOSTabListWidgetBase::StaticClass()))
			{
				auto* MosTabs = static_cast<SDK::UMOSTabListWidgetBase*>(RaceTypeTabs);
				const int32_t infoCount = MosTabs->PreregisteredTabInfoArray.Num();
				for (int32_t i = 0; i < infoCount; ++i)
				{
					const SDK::FMOSTabDescriptor& desc = MosTabs->PreregisteredTabInfoArray[i];
					const std::string tabIdLower = ToLowerAscii(desc.TabId.ToString());
					const std::string tabTextLower = ToLowerAscii(WideToUtf8(SDK::UKismetTextLibrary::Conv_TextToString(desc.TabText).ToWString()));

					const bool bMatches =
						(tabTextLower == targetLower) ||
						(tabIdLower == targetLower) ||
						(targetCategory == ERaceMapCategory::Laps && (tabTextLower == "lap" || tabIdLower.find("lap") != std::string::npos)) ||
						(targetCategory == ERaceMapCategory::Community && (tabTextLower.find("community") != std::string::npos || tabIdLower.find("community") != std::string::npos)) ||
						(targetCategory == ERaceMapCategory::Standard && (tabTextLower.find("standard") != std::string::npos || tabIdLower.find("standard") != std::string::npos));

					if (bMatches && !desc.bHidden)
					{
						outTabId = desc.TabId;
						return true;
					}
				}
			}

			// Secondary: scan registered tab IDs by name
			const int32_t tabCount = RaceTypeTabs->GetTabCount();
			for (int32_t i = 0; i < tabCount; ++i)
			{
				const SDK::FName tabId = RaceTypeTabs->GetTabIdAtIndex(i);
				const std::string tabIdLower = ToLowerAscii(tabId.ToString());
				if (tabIdLower == targetLower || tabIdLower.find(targetLower) != std::string::npos)
				{
					outTabId = tabId;
					return true;
				}
			}

			// Fallback: positional index matching ERaceExperienceMapListRaceType (0=Standard, 1=Laps, 2=Community)
			const int32_t targetIndex = static_cast<int32_t>(ToUeRaceType(targetCategory));
			if (targetIndex >= 0 && targetIndex < tabCount)
			{
				outTabId = RaceTypeTabs->GetTabIdAtIndex(targetIndex);
				return true;
			}

			return false;
		}

		void ChurnUnrealRng()
		{
			static std::mt19937 rng(static_cast<unsigned int>(
				std::chrono::steady_clock::now().time_since_epoch().count()));
			std::uniform_int_distribution<int> dist(15, 64);
			const int randomChurn = dist(rng);

			if (SDK::UKismetMathLibrary* MathLib = SDK::UKismetMathLibrary::GetDefaultObj())
			{
				for (int i = 0; i < randomChurn; ++i)
				{
					MathLib->RandomFloat();
				}
			}
		}

		int PickRandomIndex(int count)
		{
			static std::mt19937 rng(static_cast<unsigned int>(
				std::chrono::steady_clock::now().time_since_epoch().count()));
			std::uniform_int_distribution<int> dist(0, count - 1);
			return dist(rng);
		}
	}

	bool TryParseRaceMapCategory(const std::string& rawType, ERaceMapCategory& outCategory)
	{
		const std::string lower = ToLowerAscii(rawType);
		if (lower == "standard")
		{
			outCategory = ERaceMapCategory::Standard;
			return true;
		}
		if (lower == "laps" || lower == "lap")
		{
			outCategory = ERaceMapCategory::Laps;
			return true;
		}
		if (lower == "community")
		{
			outCategory = ERaceMapCategory::Community;
			return true;
		}
		return false;
	}

	const char* RaceMapCategoryToString(ERaceMapCategory category)
	{
		switch (category)
		{
		case ERaceMapCategory::Laps:
			return "laps";
		case ERaceMapCategory::Community:
			return "community";
		case ERaceMapCategory::Standard:
		default:
			return "standard";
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


	namespace
	{
		ERaceMapCategory FromUeRaceType(SDK::ERaceExperienceMapListRaceType ueType)
		{
			switch (ueType)
			{
			case SDK::ERaceExperienceMapListRaceType::Laps:
				return ERaceMapCategory::Laps;
			case SDK::ERaceExperienceMapListRaceType::Community:
				return ERaceMapCategory::Community;
			case SDK::ERaceExperienceMapListRaceType::Standard:
			default:
				return ERaceMapCategory::Standard;
			}
		}

		std::string g_activeCommunityFilterQuery;
		bool g_usedOnlineCommunitySearch = false;
		bool g_expectedSearchFieldNonEmpty = false;

		std::string TrimAsciiWhitespace(std::string s)
		{
			const auto isSpace = [](unsigned char c) { return std::isspace(c) != 0; };
			while (!s.empty() && isSpace(static_cast<unsigned char>(s.front())))
			{
				s.erase(s.begin());
			}
			while (!s.empty() && isSpace(static_cast<unsigned char>(s.back())))
			{
				s.pop_back();
			}
			return s;
		}

		std::string NormalizeSearchTokenText(const std::string& input)
		{
			std::string out;
			out.reserve(input.size());
			bool prevSpace = true;
			for (unsigned char ch : input)
			{
				if (ch == '_' || ch == '-' || ch == '.' || std::isspace(ch) != 0)
				{
					if (!prevSpace)
					{
						out.push_back(' ');
						prevSpace = true;
					}
				}
				else
				{
					out.push_back(static_cast<char>(std::tolower(ch)));
					prevSpace = false;
				}
			}
			if (!out.empty() && out.back() == ' ')
				out.pop_back();
			return out;
		}

		std::string FTextToUtf8(const SDK::FText& text)
		{
			const SDK::FString asString = SDK::UKismetTextLibrary::Conv_TextToString(text);
			return CleanPlayerNameUtf8(asString.ToWString());
		}

		std::string ReadSearchFieldTextUtf8(SDK::UMOSEditableTextBox* SearchField)
		{
			if (!IsValidLiveObject(SearchField))
				return {};
			std::string s = FTextToUtf8(SearchField->GetText());
			if (s.empty() && IsValidLiveObject(SearchField->TextBox))
			{
				s = FTextToUtf8(SearchField->TextBox->GetText());
			}
			return s;
		}

		const char* SlateVisibilityToString(SDK::ESlateVisibility vis)
		{
			switch (vis)
			{
			case SDK::ESlateVisibility::Visible: return "Visible";
			case SDK::ESlateVisibility::Collapsed: return "Collapsed";
			case SDK::ESlateVisibility::Hidden: return "Hidden";
			case SDK::ESlateVisibility::HitTestInvisible: return "HitTestInvisible";
			case SDK::ESlateVisibility::SelfHitTestInvisible: return "SelfHitTestInvisible";
			default: return "Unknown";
			}
		}

		std::vector<SDK::UCMBGlobalMapListEntryWidgetObject*> CollectCommunityEntries(SDK::UMapBuilderSearchWidget* SearchWidget)
		{
			std::vector<SDK::UCMBGlobalMapListEntryWidgetObject*> entries;
			if (!IsValidLiveObject(SearchWidget) || !IsValidLiveObject(SearchWidget->MapListWidget))
				return entries;

			SDK::UCMBGlobalMapListWidget* GlobalListWidget = SearchWidget->MapListWidget;
			const int32_t dataCount = GlobalListWidget->MapListData.Num();
			entries.reserve(static_cast<size_t>(dataCount > 0 ? dataCount : 0));
			for (int32_t i = 0; i < dataCount; ++i)
			{
				SDK::UCMBGlobalMapListEntryWidgetObject* entry = GlobalListWidget->MapListData[i];
				if (IsValidLiveObject(entry) &&
					entry->IsA(SDK::UCMBGlobalMapListEntryWidgetObject::StaticClass()) &&
					entry->MapData.mapid != 0)
				{
					entries.push_back(entry);
				}
			}

			if (entries.empty() && IsValidLiveObject(GlobalListWidget->MapListView))
			{
				const SDK::TArray<SDK::UObject*>& items = GlobalListWidget->MapListView->GetListItems();
				for (int32_t i = 0; i < items.Num(); ++i)
				{
					SDK::UObject* item = items[i];
					if (IsValidLiveObject(item) && item->IsA(SDK::UCMBGlobalMapListEntryWidgetObject::StaticClass()))
					{
						auto* entry = static_cast<SDK::UCMBGlobalMapListEntryWidgetObject*>(item);
						if (entry->MapData.mapid != 0)
							entries.push_back(entry);
					}
				}
			}

			return entries;
		}

		void SyncCommunityListViewToEntries(
			SDK::UCMBGlobalMapListWidget* GlobalListWidget,
			const std::vector<SDK::UCMBGlobalMapListEntryWidgetObject*>& targetEntries)
		{
			if (!IsValidLiveObject(GlobalListWidget) || !IsValidLiveObject(GlobalListWidget->MapListView))
				return;

			SDK::UMOSListView* listView = GlobalListWidget->MapListView;
			if (targetEntries.empty())
			{
				if (listView->GetNumItems() > 0)
				{
					listView->ClearListItems();
				}
				return;
			}

			if (targetEntries.size() <= 100)
			{
				listView->ClearListItems();
				for (SDK::UCMBGlobalMapListEntryWidgetObject* entry : targetEntries)
				{
					if (IsValidLiveObject(entry))
					{
						listView->AddItem(entry);
					}
				}
			}
			else
			{
				SDK::TAllocatedArray<SDK::UObject*> listItems(static_cast<int32_t>(targetEntries.size()));
				for (SDK::UCMBGlobalMapListEntryWidgetObject* entry : targetEntries)
				{
					if (IsValidLiveObject(entry))
					{
						listItems.Add(entry);
					}
				}
				listView->BP_SetListItems(listItems);
			}

			if (listView->GetNumItems() > 0)
			{
				listView->ScrollIndexIntoView(0);
			}
		}

		int ScoreCommunityEntryMatch(
			SDK::UCMBGlobalMapListEntryWidgetObject* entry,
			const std::string& queryLower,
			const std::string& queryNorm)
		{
			if (!IsValidLiveObject(entry) || queryLower.empty())
				return 0;

			const std::string mapRaw = CleanPlayerNameUtf8(entry->MapData.MapName.ToWString());
			const std::string creatorRaw = CleanPlayerNameUtf8(entry->MapData.CreatorName.ToWString());
			const std::string mapLower = ToLowerAscii(mapRaw);
			const std::string creatorLower = ToLowerAscii(creatorRaw);

			if (!mapLower.empty())
			{
				if (mapLower == queryLower)
					return 12;
				if (mapLower.rfind(queryLower, 0) == 0)
					return 8;
				if (mapLower.find(queryLower) != std::string::npos)
					return 4;
			}

			if (!creatorLower.empty())
			{
				if (creatorLower == queryLower)
					return 10;
				if (creatorLower.rfind(queryLower, 0) == 0)
					return 6;
				if (creatorLower.find(queryLower) != std::string::npos)
					return 2;
			}

			if (!queryNorm.empty())
			{
				const std::string mapNorm = NormalizeSearchTokenText(mapRaw);
				const std::string creatorNorm = NormalizeSearchTokenText(creatorRaw);

				if (!mapNorm.empty())
				{
					if (mapNorm == queryNorm)
						return 11;
					if (mapNorm.rfind(queryNorm, 0) == 0)
						return 7;
					if (mapNorm.find(queryNorm) != std::string::npos)
						return 3;
				}

				if (!creatorNorm.empty())
				{
					if (creatorNorm == queryNorm)
						return 9;
					if (creatorNorm.rfind(queryNorm, 0) == 0)
						return 5;
					if (creatorNorm.find(queryNorm) != std::string::npos)
						return 1;
				}
			}

			return 0;
		}

		std::vector<SDK::UCMBGlobalMapListEntryWidgetObject*> CollectFilteredCommunityEntries(
			SDK::UMapBuilderSearchWidget* SearchWidget,
			const std::string& filterQuery)
		{
			std::vector<SDK::UCMBGlobalMapListEntryWidgetObject*> entries = CollectCommunityEntries(SearchWidget);
			const std::string trimmed = TrimAsciiWhitespace(filterQuery);
			if (trimmed.empty() || entries.empty())
				return entries;

			const std::string queryLower = ToLowerAscii(trimmed);
			const std::string queryNorm = NormalizeSearchTokenText(trimmed);
			struct ScoredEntry
			{
				SDK::UCMBGlobalMapListEntryWidgetObject* Entry;
				int Score;
			};

			std::vector<ScoredEntry> matched;
			matched.reserve(entries.size());
			for (SDK::UCMBGlobalMapListEntryWidgetObject* entry : entries)
			{
				const int score = ScoreCommunityEntryMatch(entry, queryLower, queryNorm);
				if (score > 0)
				{
					matched.push_back({ entry, score });
				}
			}

			std::stable_sort(matched.begin(), matched.end(), [](const ScoredEntry& a, const ScoredEntry& b)
			{
				return a.Score > b.Score;
			});

			std::vector<SDK::UCMBGlobalMapListEntryWidgetObject*> filtered;
			filtered.reserve(matched.size());
			for (const ScoredEntry& item : matched)
			{
				filtered.push_back(item.Entry);
			}
			return filtered;
		}

		int32_t FindCommunityEntryListIndex(
			SDK::UCMBGlobalMapListWidget* GlobalListWidget,
			SDK::UCMBGlobalMapListEntryWidgetObject* targetEntry)
		{
			if (!IsValidLiveObject(GlobalListWidget) || !IsValidLiveObject(targetEntry))
				return -1;

			if (IsValidLiveObject(GlobalListWidget->MapListView))
			{
				const SDK::TArray<SDK::UObject*>& items = GlobalListWidget->MapListView->GetListItems();
				for (int32_t i = 0; i < items.Num(); ++i)
				{
					if (items[i] == targetEntry)
						return i;
				}
			}

			for (int32_t i = 0; i < GlobalListWidget->MapListData.Num(); ++i)
			{
				if (GlobalListWidget->MapListData[i] == targetEntry)
					return i;
			}

			return -1;
		}

		std::string DescribeButtonDelegates(SDK::UButton* Button)
		{
			if (!IsValidLiveObject(Button))
				return "<null>";

			const auto& invList = Button->OnClicked.InvocationList;
			std::string out = "[count=" + std::to_string(invList.Num());
			for (int32_t i = 0; i < invList.Num(); ++i)
			{
				SDK::UObject* targetObj = invList[i].Object.Get();
				const std::string fnName = invList[i].FunctionName.ToString();
				out += " {" + fnName;
				if (IsValidLiveObject(targetObj) && targetObj->Class)
				{
					if (SDK::UFunction* fn = targetObj->Class->GetFunction(invList[i].FunctionName))
					{
						out += " flags=0x" + std::to_string(static_cast<uint32_t>(fn->FunctionFlags));
					}
				}
				out += "}";
			}
			out += "]";
			return out;
		}

		void LogCommunitySearchWidgetDiagnostics(
			const char* phase,
			SDK::UW_RaceExperienceMapList_C* ActiveMapListWidget,
			SDK::UMapBuilderSearchWidget* SearchWidget)
		{
			if (!IsValidLiveObject(SearchWidget))
				return;

			const std::string fieldText = IsValidLiveObject(SearchWidget->SearchField)
				? FTextToUtf8(SearchWidget->SearchField->GetText())
				: "<null>";
			const std::string tbText = (IsValidLiveObject(SearchWidget->SearchField) && IsValidLiveObject(SearchWidget->SearchField->TextBox))
				? FTextToUtf8(SearchWidget->SearchField->TextBox->GetText())
				: "<null>";
			const int searchEnabled = IsValidLiveObject(SearchWidget->SearchButton) ? (SearchWidget->SearchButton->GetIsEnabled() ? 1 : 0) : -1;
			const int latestEnabled = IsValidLiveObject(SearchWidget->LatestButton) ? (SearchWidget->LatestButton->GetIsEnabled() ? 1 : 0) : -1;
			const int switcherIdx = IsValidLiveObject(SearchWidget->MapsWidgetSwitcher) ? SearchWidget->MapsWidgetSwitcher->GetActiveWidgetIndex() : -1;
			const int dataCount = IsValidLiveObject(SearchWidget->MapListWidget) ? SearchWidget->MapListWidget->MapListData.Num() : -1;
			const int viewCount = (IsValidLiveObject(SearchWidget->MapListWidget) && IsValidLiveObject(SearchWidget->MapListWidget->MapListView))
				? SearchWidget->MapListWidget->MapListView->GetNumItems()
				: -1;
			const char* mapListVis = IsValidLiveObject(SearchWidget->MapListWidget)
				? SlateVisibilityToString(SearchWidget->MapListWidget->GetVisibility())
				: "<null>";

			std::string communityTab = "<none>";
			if (IsValidLiveObject(ActiveMapListWidget) &&
				IsValidLiveObject(ActiveMapListWidget->CommunityMapTabList) &&
				ActiveMapListWidget->CommunityMapTabList->IsA(SDK::UCommonTabListWidgetBase::StaticClass()))
			{
				communityTab = ActiveMapListWidget->CommunityMapTabList->GetSelectedTabId().ToString();
			}

			std::string searchTypeTab = "<none>";
			const char* loadingVis = "<none>";
			const char* throbberVis = "<none>";
			if (SearchWidget->IsA(SDK::UMapBuilderSearchWidget_BP_C::StaticClass()))
			{
				auto* SearchBP = static_cast<SDK::UMapBuilderSearchWidget_BP_C*>(SearchWidget);
				if (IsValidLiveObject(SearchBP->SearchTypeTabList) &&
					SearchBP->SearchTypeTabList->IsA(SDK::UCommonTabListWidgetBase::StaticClass()))
				{
					searchTypeTab = SearchBP->SearchTypeTabList->GetSelectedTabId().ToString();
				}
				if (IsValidLiveObject(SearchBP->LoadingOverlay))
				{
					loadingVis = SlateVisibilityToString(SearchBP->LoadingOverlay->GetVisibility());
				}
				if (IsValidLiveObject(SearchBP->LoadingMapsThrobber))
				{
					throbberVis = SlateVisibilityToString(SearchBP->LoadingMapsThrobber->GetVisibility());
				}
			}

			Logger::Printf(
				"[STAGE 3][Diag:%s] field='%s' tb='%s' localFilter='%s' online=%d searchEn=%d latestEn=%d switcherIdx=%d mapListVis=%s loadingVis=%s throbberVis=%s data=%d view=%d commTab=%s typeTab=%s\n",
				phase,
				fieldText.c_str(),
				tbText.c_str(),
				g_activeCommunityFilterQuery.c_str(),
				g_usedOnlineCommunitySearch ? 1 : 0,
				searchEnabled,
				latestEnabled,
				switcherIdx,
				mapListVis,
				loadingVis,
				throbberVis,
				dataCount,
				viewCount,
				communityTab.c_str(),
				searchTypeTab.c_str());

			if (GetConfigInt("DebugWidgetInspector", 0) != 0)
			{
				Logger::Printf("[STAGE 3][Diag:%s] SearchBtnDelegates=%s LatestBtnDelegates=%s\n",
					phase,
					DescribeButtonDelegates(SearchWidget->SearchButton).c_str(),
					DescribeButtonDelegates(SearchWidget->LatestButton).c_str());
			}
		}

		bool EnsureCommunityAllMapsView(
			SDK::UW_RaceExperienceMapList_C* ActiveMapListWidget,
			SDK::UMapBuilderSearchWidget* SearchWidget)
		{
			if (!IsValidLiveObject(SearchWidget))
				return false;

			bool bChanged = false;

			if (IsValidLiveObject(ActiveMapListWidget) &&
				IsValidLiveObject(ActiveMapListWidget->CommunityMapTabList) &&
				ActiveMapListWidget->CommunityMapTabList->IsA(SDK::UCommonTabListWidgetBase::StaticClass()))
			{
				SDK::UCommonTabListWidgetBase* CommTabs = ActiveMapListWidget->CommunityMapTabList;
				const std::string activeTabLower = ToLowerAscii(CommTabs->GetSelectedTabId().ToString());
				if (activeTabLower.find("fav") != std::string::npos)
				{
					const int32_t tabCount = CommTabs->GetTabCount();
					for (int32_t i = 0; i < tabCount; ++i)
					{
						const SDK::FName tabId = CommTabs->GetTabIdAtIndex(i);
						const std::string idLower = ToLowerAscii(tabId.ToString());
						if (idLower.find("fav") == std::string::npos)
						{
							CommTabs->SelectTabByID(tabId, false);
							bChanged = true;
							break;
						}
					}
				}
			}

			if (IsValidLiveObject(SearchWidget->MapsWidgetSwitcher) &&
				SearchWidget->MapsWidgetSwitcher->GetActiveWidgetIndex() != 0)
			{
				if (SearchWidget->IsA(SDK::UMapBuilderSearchWidget_BP_C::StaticClass()))
				{
					static SDK::UFunction* OnAllMapsFunc = nullptr;
					if (FindCachedUFunction(OnAllMapsFunc, "Function MapBuilderSearchWidget_BP.MapBuilderSearchWidget_BP_C.OnGetAllMapsSelected"))
					{
						SearchWidget->ProcessEvent(OnAllMapsFunc, nullptr);
						bChanged = true;
					}
				}

				if (SearchWidget->MapsWidgetSwitcher->GetActiveWidgetIndex() != 0)
				{
					SearchWidget->MapsWidgetSwitcher->SetActiveWidgetIndex(0);
					bChanged = true;
				}
			}

			return bChanged;
		}

		void SetCommunitySearchFieldTextCleanly(
			SDK::UMapBuilderSearchWidget* SearchWidget,
			SDK::UMOSEditableTextBox* SearchField,
			const SDK::FText& targetText,
			const std::string& targetUtf8)
		{
			if (!IsValidLiveObject(SearchWidget) || !IsValidLiveObject(SearchField))
				return;

			const std::string currentUtf8 = ReadSearchFieldTextUtf8(SearchField);
			if (targetUtf8.empty())
			{
				g_expectedSearchFieldNonEmpty = false;
				if (currentUtf8.empty())
					return;

				if (IsValidLiveObject(SearchField->ClearTextButton) &&
					SearchField->ClearTextButton->IsVisible() &&
					SearchField->ClearTextButton->GetIsEnabled())
				{
					SearchField->ClearTextButton->HandleButtonClicked();
				}

				if (!FTextToUtf8(SearchField->GetText()).empty())
				{
					SearchField->SetText(targetText);
				}
				if (IsValidLiveObject(SearchField->TextBox) &&
					!FTextToUtf8(SearchField->TextBox->GetText()).empty())
				{
					SearchField->TextBox->SetText(targetText);
				}
				SearchWidget->OnSearchFieldTextChanged(targetText);
				return;
			}

			if (FTextToUtf8(SearchField->GetText()) != targetUtf8)
			{
				SearchField->SetText(targetText);
			}
			if (IsValidLiveObject(SearchField->TextBox) &&
				FTextToUtf8(SearchField->TextBox->GetText()) != targetUtf8)
			{
				SearchField->TextBox->SetText(targetText);
			}
			SearchWidget->OnSearchFieldTextChanged(targetText);
			g_expectedSearchFieldNonEmpty = !ReadSearchFieldTextUtf8(SearchField).empty();
		}

		bool TriggerSearchWidgetButton(
			SDK::UMapBuilderSearchWidget* SearchWidget,
			SDK::UButton* Button,
			const char* expectedNativeMethodName,
			void (SDK::UMapBuilderSearchWidget::*nativeMethod)())
		{
			if (!IsValidLiveObject(SearchWidget))
				return false;

			bool bInvokedAny = false;
			bool bInvokedNative = false;

			if (IsValidLiveObject(Button))
			{
				const auto& clickedInvList = Button->OnClicked.InvocationList;
				for (int32_t i = 0; i < clickedInvList.Num(); ++i)
				{
					const SDK::FScriptDelegate& del = clickedInvList[i];
					SDK::UObject* targetObj = del.Object.Get();
					if (!IsValidLiveObject(targetObj) || !targetObj->Class)
						continue;

					const std::string delName = del.FunctionName.ToString();
					if (targetObj == SearchWidget && delName == expectedNativeMethodName)
					{
						(SearchWidget->*nativeMethod)();
						bInvokedAny = true;
						bInvokedNative = true;
						continue;
					}

					if (SDK::UFunction* fn = targetObj->Class->GetFunction(del.FunctionName))
					{
						const bool bIsNative = (static_cast<uint32_t>(fn->FunctionFlags) & static_cast<uint32_t>(SDK::EFunctionFlags::Native)) != 0;
						if (bIsNative)
						{
							auto savedFlags = fn->FunctionFlags;
							fn->FunctionFlags |= SDK::EFunctionFlags::Native;
							targetObj->ProcessEvent(fn, nullptr);
							fn->FunctionFlags = savedFlags;
						}
						else
						{
							targetObj->ProcessEvent(fn, nullptr);
						}
						bInvokedAny = true;
					}
				}
			}

			if (!bInvokedNative)
			{
				(SearchWidget->*nativeMethod)();
				bInvokedAny = true;
			}

			return bInvokedAny;
		}
	}

	void ClearCommunityMapFilter()
	{
		const bool hadLocalFilter = !g_activeCommunityFilterQuery.empty();
		g_activeCommunityFilterQuery.clear();
		g_expectedSearchFieldNonEmpty = false;

		if (hadLocalFilter && !g_usedOnlineCommunitySearch)
		{
			if (SDK::UW_RaceExperienceMapList_C* ActiveMapListWidget = FindActiveRaceMapListWidget())
			{
				SDK::UMapBuilderSearchWidget* SearchWidget = ActiveMapListWidget->CustomMapBuilderSearchWidget;
				if (IsValidLiveObject(SearchWidget) && IsValidLiveObject(SearchWidget->MapListWidget))
				{
					const std::vector<SDK::UCMBGlobalMapListEntryWidgetObject*> allEntries =
						CollectCommunityEntries(SearchWidget);
					if (!allEntries.empty() &&
						IsValidLiveObject(SearchWidget->MapListWidget->MapListView) &&
						static_cast<size_t>(SearchWidget->MapListWidget->MapListView->GetNumItems()) != allEntries.size())
					{
						SyncCommunityListViewToEntries(SearchWidget->MapListWidget, allEntries);
					}
				}
			}
		}
	}

	bool SyncCommunityManualUiReset()
	{
		if (g_activeCommunityFilterQuery.empty() || !g_expectedSearchFieldNonEmpty)
			return false;

		SDK::UW_RaceExperienceMapList_C* ActiveMapListWidget = FindActiveRaceMapListWidget();
		if (!ActiveMapListWidget)
			return false;

		SDK::UMapBuilderSearchWidget* SearchWidget = ActiveMapListWidget->CustomMapBuilderSearchWidget;
		if (!IsValidLiveObject(SearchWidget) || !IsValidLiveObject(SearchWidget->SearchField))
			return false;

		if (!IsCommunityMapsFetching() && ReadSearchFieldTextUtf8(SearchWidget->SearchField).empty())
		{
			ClearCommunityMapFilter();
			Logger::Printf("[STAGE 3] SearchField was cleared manually in UI; restored full Community map list.\n");
			return true;
		}
		return false;
	}

	std::string GetActiveCommunityMapFilter()
	{
		return g_activeCommunityFilterQuery;
	}

	bool GetCurrentRaceMapCategory(ERaceMapCategory& outCategory)
	{
		SDK::UW_RaceExperienceMapList_C* ActiveMapListWidget = FindActiveRaceMapListWidget();
		if (!ActiveMapListWidget)
			return false;

		SDK::ERaceExperienceMapListRaceType currentUeType = SDK::ERaceExperienceMapListRaceType::Standard;
		if (TryGetSelectedRaceType(ActiveMapListWidget, currentUeType))
		{
			outCategory = FromUeRaceType(currentUeType);
			return true;
		}

		static SDK::UFunction* IsCommunityFunc = nullptr;
		if (FindCachedUFunction(IsCommunityFunc, "Function W_RaceExperienceMapList.W_RaceExperienceMapList_C.IsCommunityTabSelected"))
		{
			struct
			{
				bool IsSelected;
			} Params{ false };
			ActiveMapListWidget->ProcessEvent(IsCommunityFunc, &Params);
			if (Params.IsSelected)
			{
				outCategory = ERaceMapCategory::Community;
				return true;
			}
		}

		if (IsValidLiveObject(ActiveMapListWidget->RaceTypeTabs) &&
			ActiveMapListWidget->RaceTypeTabs->IsA(SDK::UCommonTabListWidgetBase::StaticClass()))
		{
			const SDK::FName activeTabId = ActiveMapListWidget->RaceTypeTabs->GetSelectedTabId();
			const std::string tabLower = ToLowerAscii(activeTabId.ToString());
			if (tabLower.find("community") != std::string::npos)
			{
				outCategory = ERaceMapCategory::Community;
				return true;
			}
			if (tabLower.find("lap") != std::string::npos)
			{
				outCategory = ERaceMapCategory::Laps;
				return true;
			}
			if (tabLower.find("standard") != std::string::npos)
			{
				outCategory = ERaceMapCategory::Standard;
				return true;
			}
		}

		outCategory = ERaceMapCategory::Standard;
		return true;
	}

	bool SwitchToRaceMapCategory(ERaceMapCategory targetCategory, bool* outDidSwitch)
	{
		if (outDidSwitch)
			*outDidSwitch = false;

		SDK::UW_RaceExperienceMapList_C* ActiveMapListWidget = FindActiveRaceMapListWidget();
		if (!ActiveMapListWidget)
		{
			Logger::Printf("[STAGE 3] Could not find active W_RaceExperienceMapList_C widget.\n");
			return false;
		}

		SDK::ERaceExperienceMapListRaceType currentUeType = SDK::ERaceExperienceMapListRaceType::Standard;
		const SDK::ERaceExperienceMapListRaceType targetUeType = ToUeRaceType(targetCategory);
		if (TryGetSelectedRaceType(ActiveMapListWidget, currentUeType) && currentUeType == targetUeType)
		{
			if (targetCategory != ERaceMapCategory::Community)
			{
				ClearCommunityMapFilter();
				g_usedOnlineCommunitySearch = false;
			}
			return true;
		}

		if (!IsValidLiveObject(ActiveMapListWidget->RaceTypeTabs) ||
			!ActiveMapListWidget->RaceTypeTabs->IsA(SDK::UCommonTabListWidgetBase::StaticClass()))
		{
			Logger::Printf("[STAGE 3] RaceTypeTabs widget is missing or invalid.\n");
			return false;
		}

		SDK::FName targetTabId{};
		if (!TryResolveRaceTypeTabId(ActiveMapListWidget->RaceTypeTabs, targetCategory, targetTabId))
		{
			Logger::Printf("[STAGE 3] Failed to resolve tab ID for category '%s'.\n", RaceMapCategoryToString(targetCategory));
			return false;
		}

		bool bSelected = ActiveMapListWidget->RaceTypeTabs->SelectTabByID(targetTabId, false);
		Logger::Printf("[STAGE 3] Switched RaceTypeTabs to '%s' (TabId=%s, SelectTabByID=%d)\n",
			RaceMapCategoryToString(targetCategory),
			targetTabId.ToString().c_str(),
			bSelected ? 1 : 0);

		if (!bSelected || (TryGetSelectedRaceType(ActiveMapListWidget, currentUeType) && currentUeType != targetUeType))
		{
			if (SDK::UCommonButtonBase* TabBtn = ActiveMapListWidget->RaceTypeTabs->GetTabButtonBaseByID(targetTabId))
			{
				if (IsValidLiveObject(TabBtn) && TabBtn->IsA(SDK::UW_MOSButton_Default_C::StaticClass()))
				{
					auto* MosBtn = static_cast<SDK::UW_MOSButton_Default_C*>(TabBtn);
					MosBtn->BP_OnPressed();
					MosBtn->HandleButtonPressed();
					MosBtn->HandleButtonClicked();
					MosBtn->BP_OnReleased();
					MosBtn->HandleButtonReleased();
					bSelected = true;
				}
			}
		}

		if (!bSelected)
		{
			if (!TryGetSelectedRaceType(ActiveMapListWidget, currentUeType) || currentUeType != targetUeType)
			{
				return false;
			}
		}

		ClearCommunityMapFilter();
		g_usedOnlineCommunitySearch = false;

		if (outDidSwitch)
			*outDidSwitch = true;

		return true;
	}

	bool IsCommunityMapsFetching()
	{
		SDK::UW_RaceExperienceMapList_C* ActiveMapListWidget = FindActiveRaceMapListWidget();
		if (!ActiveMapListWidget)
			return false;

		SDK::UMapBuilderSearchWidget* SearchWidget = ActiveMapListWidget->CustomMapBuilderSearchWidget;
		if (!IsValidLiveObject(SearchWidget) || !SearchWidget->IsVisible())
			return false;

		if (SearchWidget->IsA(SDK::UMapBuilderSearchWidget_BP_C::StaticClass()))
		{
			auto* SearchBP = static_cast<SDK::UMapBuilderSearchWidget_BP_C*>(SearchWidget);
			if (IsValidLiveObject(SearchBP->LoadingOverlay) && SearchBP->LoadingOverlay->IsVisible())
			{
				return true;
			}
		}

		return false;
	}

	bool IsRaceCategoryLoading(ERaceMapCategory targetCategory)
	{
		SDK::UW_RaceExperienceMapList_C* ActiveMapListWidget = FindActiveRaceMapListWidget();
		if (!ActiveMapListWidget)
			return false;

		if (targetCategory == ERaceMapCategory::Standard || targetCategory == ERaceMapCategory::Laps)
		{
			SDK::UW_UserFacingExperienceMapList_C* MapListWidget = ActiveMapListWidget->MapList;
			if (!IsValidLiveObject(MapListWidget) || !MapListWidget->IsVisible())
				return true;

			bool bLoaded = MapListWidget->bMapsLoaded;
			static SDK::UFunction* AreMapsLoadedFunc = nullptr;
			if (FindCachedUFunction(AreMapsLoadedFunc, "Function W_UserFacingExperienceMapList.W_UserFacingExperienceMapList_C.AreMapsLoaded"))
			{
				struct
				{
					bool bMapsLoaded;
				} Params{ false };
				MapListWidget->ProcessEvent(AreMapsLoadedFunc, &Params);
				bLoaded = Params.bMapsLoaded;
			}

			return !bLoaded;
		}

		SDK::UMapBuilderSearchWidget* SearchWidget = ActiveMapListWidget->CustomMapBuilderSearchWidget;
		if (!IsValidLiveObject(SearchWidget) || !SearchWidget->IsVisible())
			return true;

		return IsCommunityMapsFetching();
	}

	bool AreRaceMapsReady(ERaceMapCategory targetCategory)
	{
		SDK::UW_RaceExperienceMapList_C* ActiveMapListWidget = FindActiveRaceMapListWidget();
		if (!ActiveMapListWidget)
			return false;

		SDK::ERaceExperienceMapListRaceType currentUeType = SDK::ERaceExperienceMapListRaceType::Standard;
		if (TryGetSelectedRaceType(ActiveMapListWidget, currentUeType) &&
			currentUeType != ToUeRaceType(targetCategory))
		{
			return false;
		}

		if (targetCategory == ERaceMapCategory::Standard || targetCategory == ERaceMapCategory::Laps)
		{
			SDK::UW_UserFacingExperienceMapList_C* MapListWidget = ActiveMapListWidget->MapList;
			if (!IsValidLiveObject(MapListWidget) || !MapListWidget->IsVisible())
				return false;

			bool bLoaded = MapListWidget->bMapsLoaded;
			static SDK::UFunction* AreMapsLoadedFunc = nullptr;
			if (FindCachedUFunction(AreMapsLoadedFunc, "Function W_UserFacingExperienceMapList.W_UserFacingExperienceMapList_C.AreMapsLoaded"))
			{
				struct
				{
					bool bMapsLoaded;
				} Params{ false };
				MapListWidget->ProcessEvent(AreMapsLoadedFunc, &Params);
				bLoaded = Params.bMapsLoaded;
			}

			if (!bLoaded)
				return false;

			if (!IsValidLiveObject(MapListWidget->MapList))
				return false;

			return MapListWidget->MapList->GetListItems().Num() > 0;
		}

		// Community category
		SDK::UMapBuilderSearchWidget* SearchWidget = ActiveMapListWidget->CustomMapBuilderSearchWidget;
		if (!IsValidLiveObject(SearchWidget) || !SearchWidget->IsVisible())
			return false;

		if (IsCommunityMapsFetching())
			return false;

		return !CollectFilteredCommunityEntries(SearchWidget, g_activeCommunityFilterQuery).empty();
	}

	CommunitySearchStartResult StartCommunityMapSearch(const std::string& query)
	{
		CommunitySearchStartResult result{};

		SDK::UW_RaceExperienceMapList_C* ActiveMapListWidget = FindActiveRaceMapListWidget();
		if (!ActiveMapListWidget)
		{
			result.ErrorMessage = "Could not find the active race map list widget.";
			return result;
		}

		ERaceMapCategory currentCategory = ERaceMapCategory::Standard;
		if (!GetCurrentRaceMapCategory(currentCategory) || currentCategory != ERaceMapCategory::Community)
		{
			result.ErrorMessage = "Community tab is not currently active. Use switch_race_category with 'community' first.";
			return result;
		}

		SDK::UMapBuilderSearchWidget* SearchWidget = ActiveMapListWidget->CustomMapBuilderSearchWidget;
		if (!IsValidLiveObject(SearchWidget) || !SearchWidget->IsVisible())
		{
			result.ErrorMessage = "Could not find the visible MapBuilderSearchWidget.";
			return result;
		}

		SDK::UMOSEditableTextBox* SearchField = SearchWidget->SearchField;
		if (!IsValidLiveObject(SearchField))
		{
			result.ErrorMessage = "Could not find the Community SearchField widget.";
			return result;
		}

		const std::string trimmedQuery = TrimAsciiWhitespace(query);
		LogCommunitySearchWidgetDiagnostics("PreSearch", ActiveMapListWidget, SearchWidget);

		// Reset path (""): clear local filter, clear SearchField cleanly, and either restore MapListView or click Latest
		if (trimmedQuery.empty())
		{
			const bool wasOnlineSearch = g_usedOnlineCommunitySearch;
			ClearCommunityMapFilter();
			EnsureCommunityAllMapsView(ActiveMapListWidget, SearchWidget);

			const std::vector<SDK::UCMBGlobalMapListEntryWidgetObject*> allDataEntries = CollectCommunityEntries(SearchWidget);
			const SDK::FText emptyText = SDK::UKismetTextLibrary::Conv_StringToText(SDK::FString(L""));
			SetCommunitySearchFieldTextCleanly(SearchWidget, SearchField, emptyText, "");

			result.bStarted = true;
			result.bWasReset = true;

			if (!wasOnlineSearch && !allDataEntries.empty() && !IsCommunityMapsFetching())
			{
				if (IsValidLiveObject(SearchWidget->MapListWidget) &&
					IsValidLiveObject(SearchWidget->MapListWidget->MapListView) &&
					static_cast<size_t>(SearchWidget->MapListWidget->MapListView->GetNumItems()) != allDataEntries.size())
				{
					SyncCommunityListViewToEntries(SearchWidget->MapListWidget, allDataEntries);
				}

				result.bCompletedSynchronously = true;
				LogCommunitySearchWidgetDiagnostics("PostLocalReset", ActiveMapListWidget, SearchWidget);
				Logger::Printf("[STAGE 3] Reset Community map filter locally (UI shows %zu Latest map(s)).\n",
					allDataEntries.size());
				return result;
			}

			g_usedOnlineCommunitySearch = false;
			if (IsValidLiveObject(SearchWidget->LatestButton) && SearchWidget->LatestButton->GetIsEnabled())
			{
				TriggerSearchWidgetButton(
					SearchWidget,
					SearchWidget->LatestButton,
					"OnLatestButtonClicked",
					&SDK::UMapBuilderSearchWidget::OnLatestButtonClicked);
			}
			else
			{
				SearchWidget->OnLatestButtonClicked();
			}

			if (!IsCommunityMapsFetching() && CollectCommunityEntries(SearchWidget).empty())
			{
				SearchWidget->GetMaps();
			}

			result.bSawLoading = IsCommunityMapsFetching();
			LogCommunitySearchWidgetDiagnostics("PostReset", ActiveMapListWidget, SearchWidget);
			Logger::Printf("[STAGE 3] Triggered Community Latest reset (sawLoading=%d)\n",
				result.bSawLoading ? 1 : 0);
			return result;
		}

		const std::wstring wQuery = Utf8ToWide(trimmedQuery);
		if (wQuery.empty())
		{
			result.ErrorMessage = "Invalid UTF-8 encoding in search query.";
			return result;
		}
		const SDK::FText ueText = SDK::UKismetTextLibrary::Conv_StringToText(SDK::FString(wQuery.c_str()));

		// Non-destructive local filter first: matches map names OR creators in MapListData,
		// updates SearchField visually and filters MapListView without wiping MapListData via SearchButton.
		const std::vector<SDK::UCMBGlobalMapListEntryWidgetObject*> localMatches =
			CollectFilteredCommunityEntries(SearchWidget, trimmedQuery);
		if (!localMatches.empty())
		{
			g_activeCommunityFilterQuery = trimmedQuery;
			EnsureCommunityAllMapsView(ActiveMapListWidget, SearchWidget);
			SetCommunitySearchFieldTextCleanly(SearchWidget, SearchField, ueText, trimmedQuery);
			SyncCommunityListViewToEntries(SearchWidget->MapListWidget, localMatches);

			result.bStarted = true;
			result.bCompletedSynchronously = true;
			result.bUsedLocalFilter = true;
			result.AppliedQuery = trimmedQuery;
			LogCommunitySearchWidgetDiagnostics("PostLocalFilter", ActiveMapListWidget, SearchWidget);
			Logger::Printf("[STAGE 3] Matched %zu loaded Community map(s) locally for '%s' (SearchField & MapListView updated).\n",
				localMatches.size(),
				trimmedQuery.c_str());
			return result;
		}

		// Fallback to in-game Creator/StreamerTag search when nothing in the currently loaded list matches
		if (IsCommunityMapsFetching())
		{
			result.ErrorMessage = "Community maps are still loading. Wait a moment and try again.";
			return result;
		}

		if (IsValidLiveObject(SearchWidget->SearchButton) && !SearchWidget->SearchButton->GetIsEnabled())
		{
			result.ErrorMessage = "The Community search button is currently disabled (possibly on search cooldown). Try again in a moment or pass \"\" to reset.";
			return result;
		}

		ClearCommunityMapFilter();
		EnsureCommunityAllMapsView(ActiveMapListWidget, SearchWidget);
		SetCommunitySearchFieldTextCleanly(SearchWidget, SearchField, ueText, trimmedQuery);

		if (IsValidLiveObject(SearchWidget->SearchButton) && !SearchWidget->SearchButton->GetIsEnabled())
		{
			result.ErrorMessage = "The Community search button is currently disabled for that query. Try again in a moment or pass \"\" to reset.";
			return result;
		}

		g_usedOnlineCommunitySearch = true;
		TriggerSearchWidgetButton(
			SearchWidget,
			SearchWidget->SearchButton,
			"OnSearchButtonClicked",
			&SDK::UMapBuilderSearchWidget::OnSearchButtonClicked);

		result.bStarted = true;
		result.AppliedQuery = trimmedQuery;
		result.bSawLoading = IsCommunityMapsFetching();
		LogCommunitySearchWidgetDiagnostics("PostSearch", ActiveMapListWidget, SearchWidget);
		Logger::Printf("[STAGE 3] Started online Community UI search for '%s' (sawLoading=%d)\n",
			trimmedQuery.c_str(),
			result.bSawLoading ? 1 : 0);
		return result;
	}

	size_t GetFilteredCommunityMapCount()
	{
		SDK::UW_RaceExperienceMapList_C* ActiveMapListWidget = FindActiveRaceMapListWidget();
		if (!ActiveMapListWidget)
			return 0;

		SDK::UMapBuilderSearchWidget* SearchWidget = ActiveMapListWidget->CustomMapBuilderSearchWidget;
		if (!IsValidLiveObject(SearchWidget))
			return 0;

		return CollectFilteredCommunityEntries(SearchWidget, g_activeCommunityFilterQuery).size();
	}

	std::vector<CommunityMapInfo> GetVisibleCommunityMaps(size_t maxResults)
	{
		std::vector<CommunityMapInfo> outMaps;

		SDK::UW_RaceExperienceMapList_C* ActiveMapListWidget = FindActiveRaceMapListWidget();
		if (!ActiveMapListWidget)
			return outMaps;

		SDK::UMapBuilderSearchWidget* SearchWidget = ActiveMapListWidget->CustomMapBuilderSearchWidget;
		if (!IsValidLiveObject(SearchWidget))
			return outMaps;

		const std::vector<SDK::UCMBGlobalMapListEntryWidgetObject*> entries =
			CollectFilteredCommunityEntries(SearchWidget, g_activeCommunityFilterQuery);
		const size_t limit = (maxResults > 0 && entries.size() > maxResults) ? maxResults : entries.size();
		outMaps.reserve(limit);

		for (size_t i = 0; i < limit; ++i)
		{
			SDK::UCMBGlobalMapListEntryWidgetObject* entry = entries[i];
			CommunityMapInfo info;
			info.MapId = entry->MapData.mapid;
			info.MapName = CleanPlayerNameUtf8(entry->MapData.MapName.ToWString());
			info.CreatorName = CleanPlayerNameUtf8(entry->MapData.CreatorName.ToWString());
			info.Rating = entry->MapData.Rating;
			info.TotalRaces = entry->MapData.TotalRaces;
			if (info.MapName.empty())
			{
				info.MapName = "Community Map #" + std::to_string(info.MapId);
			}
			outMaps.push_back(std::move(info));
		}

		return outMaps;
	}

	namespace
	{
		RandomizeMapResult ClickCommunityMapEntry(
			SDK::UW_RaceExperienceMapList_C* ActiveMapListWidget,
			SDK::UMapBuilderSearchWidget* SearchWidget,
			SDK::UCMBGlobalMapListEntryWidgetObject* chosenEntry)
		{
			RandomizeMapResult result{};
			if (!IsValidLiveObject(ActiveMapListWidget) ||
				!IsValidLiveObject(SearchWidget) ||
				!IsValidLiveObject(chosenEntry))
			{
				result.ErrorMessage = "Invalid community map entry.";
				return result;
			}

			SDK::UCMBGlobalMapListWidget* GlobalListWidget = SearchWidget->MapListWidget;
			const int32_t realListIndex = FindCommunityEntryListIndex(GlobalListWidget, chosenEntry);
			if (realListIndex >= 0 && IsValidLiveObject(GlobalListWidget) && IsValidLiveObject(GlobalListWidget->MapListView))
			{
				GlobalListWidget->MapListView->SetSelectedIndex(realListIndex);
				GlobalListWidget->MapListView->ScrollIndexIntoView(realListIndex);
			}

			SearchWidget->OnMapClicked(chosenEntry);
			SDK::FGlobalCustomMap customMap = ActiveMapListWidget->GetSelectedCustomMap();
			if (customMap.mapid == 0 || customMap.mapid != chosenEntry->MapData.mapid)
			{
				ActiveMapListWidget->OnCustomMapClicked(chosenEntry);
				customMap = ActiveMapListWidget->GetSelectedCustomMap();
			}

			if (customMap.mapid != 0)
			{
				result.MapName = CleanPlayerNameUtf8(customMap.MapName.ToWString());
				result.CreatorName = CleanPlayerNameUtf8(customMap.CreatorName.ToWString());
				if (result.MapName.empty())
					result.MapName = CleanPlayerNameUtf8(chosenEntry->MapData.MapName.ToWString());
				if (result.MapName.empty())
					result.MapName = "Community Map #" + std::to_string(customMap.mapid);

				result.bSuccess = true;
				Logger::Printf("[STAGE 3] Selected Community Map: %s (ID=%d, Creator=%s, listIdx=%d) <<\n",
					result.MapName.c_str(),
					customMap.mapid,
					result.CreatorName.c_str(),
					realListIndex);
				return result;
			}

			result.ErrorMessage = "Clicked the community map, but it did not become selected.";
			return result;
		}
	}

	RandomizeMapResult SelectCommunityMapByIndex(size_t zeroBasedIndex)
	{
		RandomizeMapResult result{};

		if (!SDK::UObject::GObjects)
		{
			result.ErrorMessage = "Unreal GObjects is not initialized.";
			return result;
		}

		SDK::UW_RaceExperienceMapList_C* ActiveMapListWidget = FindActiveRaceMapListWidget();
		if (!ActiveMapListWidget)
		{
			result.ErrorMessage = "Could not find the active race map list widget.";
			return result;
		}

		ERaceMapCategory currentCategory = ERaceMapCategory::Standard;
		if (!GetCurrentRaceMapCategory(currentCategory) || currentCategory != ERaceMapCategory::Community)
		{
			result.ErrorMessage = "Community tab is not currently active. Use switch_race_category with 'community' first.";
			return result;
		}

		SDK::UMapBuilderSearchWidget* SearchWidget = ActiveMapListWidget->CustomMapBuilderSearchWidget;
		if (!IsValidLiveObject(SearchWidget) || !SearchWidget->IsVisible())
		{
			result.ErrorMessage = "Could not find the visible MapBuilderSearchWidget.";
			return result;
		}

		const std::vector<SDK::UCMBGlobalMapListEntryWidgetObject*> entries =
			CollectFilteredCommunityEntries(SearchWidget, g_activeCommunityFilterQuery);
		if (entries.empty())
		{
			result.ErrorMessage = "No community maps are currently listed. Use search_community_maps first.";
			return result;
		}

		if (entries.size() >= 20)
		{
			result.ErrorMessage = "There are " + std::to_string(entries.size()) + " results; you should use random, or search!";
			return result;
		}

		if (zeroBasedIndex >= entries.size())
		{
			result.ErrorMessage = "Invalid map index " + std::to_string(zeroBasedIndex + 1) +
				". Please choose a number between 1 and " + std::to_string(entries.size()) + ".";
			return result;
		}

		return ClickCommunityMapEntry(ActiveMapListWidget, SearchWidget, entries[zeroBasedIndex]);
	}

	RandomizeMapResult SelectCommunityMap(const std::string& mapName)
	{
		RandomizeMapResult result{};

		if (!SDK::UObject::GObjects)
		{
			result.ErrorMessage = "Unreal GObjects is not initialized.";
			return result;
		}

		SDK::UW_RaceExperienceMapList_C* ActiveMapListWidget = FindActiveRaceMapListWidget();
		if (!ActiveMapListWidget)
		{
			result.ErrorMessage = "Could not find the active race map list widget.";
			return result;
		}

		ERaceMapCategory currentCategory = ERaceMapCategory::Standard;
		if (!GetCurrentRaceMapCategory(currentCategory) || currentCategory != ERaceMapCategory::Community)
		{
			result.ErrorMessage = "Community tab is not currently active. Use switch_race_category with 'community' first.";
			return result;
		}

		SDK::UMapBuilderSearchWidget* SearchWidget = ActiveMapListWidget->CustomMapBuilderSearchWidget;
		if (!IsValidLiveObject(SearchWidget) || !SearchWidget->IsVisible())
		{
			result.ErrorMessage = "Could not find the visible MapBuilderSearchWidget.";
			return result;
		}

		std::vector<SDK::UCMBGlobalMapListEntryWidgetObject*> entries =
			CollectFilteredCommunityEntries(SearchWidget, g_activeCommunityFilterQuery);
		if (entries.empty())
		{
			entries = CollectCommunityEntries(SearchWidget);
		}
		if (entries.empty())
		{
			result.ErrorMessage = "No community maps are currently listed. Try searching with search_community_maps first.";
			return result;
		}

		const std::string trimmedMapName = TrimAsciiWhitespace(mapName);
		const std::string queryLower = ToLowerAscii(trimmedMapName);
		const std::string queryNorm = NormalizeSearchTokenText(trimmedMapName);
		auto findBestMatch = [&queryLower, &queryNorm](const std::vector<SDK::UCMBGlobalMapListEntryWidgetObject*>& pool) -> int
		{
			int bestIdx = -1;
			int bestScore = 0; // 6=exact, 5=exact(norm), 4=prefix, 3=prefix(norm), 2=substr, 1=substr(norm)
			for (size_t i = 0; i < pool.size(); ++i)
			{
				const std::string candidateName = CleanPlayerNameUtf8(pool[i]->MapData.MapName.ToWString());
				const std::string candidateLower = ToLowerAscii(candidateName);
				if (candidateLower.empty())
					continue;

				int score = 0;
				if (!queryLower.empty())
				{
					if (candidateLower == queryLower)
						score = 6;
					else if (candidateLower.rfind(queryLower, 0) == 0)
						score = 4;
					else if (candidateLower.find(queryLower) != std::string::npos)
						score = 2;
				}

				if (score == 0 && !queryNorm.empty())
				{
					const std::string candidateNorm = NormalizeSearchTokenText(candidateName);
					if (!candidateNorm.empty())
					{
						if (candidateNorm == queryNorm)
							score = 5;
						else if (candidateNorm.rfind(queryNorm, 0) == 0)
							score = 3;
						else if (candidateNorm.find(queryNorm) != std::string::npos)
							score = 1;
					}
				}

				if (score > bestScore)
				{
					bestScore = score;
					bestIdx = static_cast<int>(i);
					if (score == 6)
						break;
				}
			}
			return bestIdx;
		};

		int bestIdx = findBestMatch(entries);
		if (bestIdx < 0 && !g_activeCommunityFilterQuery.empty())
		{
			const std::vector<SDK::UCMBGlobalMapListEntryWidgetObject*> allEntries = CollectCommunityEntries(SearchWidget);
			const int fallbackIdx = findBestMatch(allEntries);
			if (fallbackIdx >= 0)
			{
				entries = std::move(allEntries);
				bestIdx = fallbackIdx;
			}
		}

		if (bestIdx < 0)
		{
			result.ErrorMessage = "No community map matching '" + mapName + "' was found in the current list.";
			return result;
		}

		return ClickCommunityMapEntry(ActiveMapListWidget, SearchWidget, entries[static_cast<size_t>(bestIdx)]);
	}

	RandomizeMapResult RandomizeRaceMap(ERaceMapCategory targetCategory)
	{
		RandomizeMapResult result{};

		if (!SDK::UObject::GObjects)
		{
			result.ErrorMessage = "Unreal GObjects is not initialized.";
			return result;
		}

		SDK::UW_RaceExperienceMapList_C* ActiveMapListWidget = FindActiveRaceMapListWidget();
		if (!ActiveMapListWidget)
		{
			result.ErrorMessage = "Could not find the active race map list widget.";
			return result;
		}

		ChurnUnrealRng();

		SDK::UW_MOSButton_Default_C* ActiveRandomButton = FindVisibleRandomButton(ActiveMapListWidget);

		if (targetCategory == ERaceMapCategory::Standard || targetCategory == ERaceMapCategory::Laps)
		{
			if (ActiveRandomButton)
			{
				ActiveRandomButton->BP_OnPressed();
				ActiveRandomButton->HandleButtonPressed();
				ActiveRandomButton->HandleButtonClicked();
				ActiveRandomButton->BP_OnReleased();
				ActiveRandomButton->HandleButtonReleased();
			}
			else if (IsValidLiveObject(ActiveMapListWidget->MapList))
			{
				static SDK::UFunction* SelectRandomMapFunc = nullptr;
				if (FindCachedUFunction(SelectRandomMapFunc, "Function W_UserFacingExperienceMapList.W_UserFacingExperienceMapList_C.SelectRandomMap"))
				{
					ActiveMapListWidget->MapList->ProcessEvent(SelectRandomMapFunc, nullptr);
				}
			}
			else
			{
				result.ErrorMessage = "Could not find the randomize map button or map list.";
				return result;
			}

			static SDK::UFunction* GetMapFunc = nullptr;
			if (FindCachedUFunction(GetMapFunc, "Function W_RaceExperienceMapList.W_RaceExperienceMapList_C.GetSelectedStudioMap"))
			{
				struct
				{
					SDK::UObject* SelectedMap;
				} Params = { nullptr };

				ActiveMapListWidget->ProcessEvent(GetMapFunc, &Params);

				if (!IsValidLiveObject(Params.SelectedMap) && IsValidLiveObject(ActiveMapListWidget->MapList))
				{
					static SDK::UFunction* SelectRandomMapFunc = nullptr;
					if (FindCachedUFunction(SelectRandomMapFunc, "Function W_UserFacingExperienceMapList.W_UserFacingExperienceMapList_C.SelectRandomMap"))
					{
						ActiveMapListWidget->MapList->ProcessEvent(SelectRandomMapFunc, nullptr);
						ActiveMapListWidget->ProcessEvent(GetMapFunc, &Params);
					}
				}

				if (IsValidLiveObject(Params.SelectedMap) &&
					Params.SelectedMap->IsA(SDK::UMOSUserFacingExperienceDefinition::StaticClass()))
				{
					auto* MapDef = static_cast<SDK::UMOSUserFacingExperienceDefinition*>(Params.SelectedMap);
					std::string mapName = CleanPlayerNameUtf8(
						SDK::UKismetTextLibrary::Conv_TextToString(MapDef->TileTitle).ToWString());
					if (mapName.empty())
					{
						mapName = CleanPlayerNameUtf8(
							SDK::UKismetTextLibrary::Conv_TextToString(MapDef->GetMapTitle()).ToWString());
					}
					if (mapName.empty())
					{
						mapName = MapDef->GetMapName().ToString();
					}

					result.bSuccess = !mapName.empty();
					result.MapName = mapName.empty() ? "Unknown Map" : mapName;
					if (result.bSuccess)
					{
						Logger::Printf("[STAGE 3] Selected %s Map: %s <<\n",
							RaceMapCategoryToString(targetCategory),
							result.MapName.c_str());
					}
					else
					{
						result.ErrorMessage = "Selected map had no readable name.";
					}
					return result;
				}
			}

			result.ErrorMessage = "Could not read the selected map after randomizing.";
			return result;
		}

		// Community category
		SDK::UMapBuilderSearchWidget* SearchWidget = ActiveMapListWidget->CustomMapBuilderSearchWidget;
		const std::vector<SDK::UCMBGlobalMapListEntryWidgetObject*> candidates =
			CollectFilteredCommunityEntries(SearchWidget, g_activeCommunityFilterQuery);
		if (candidates.empty())
		{
			result.ErrorMessage = "No community maps are currently listed to randomize from. Try clearing or changing the search query.";
			return result;
		}

		SDK::FGlobalCustomMap customMap{};
		if (g_activeCommunityFilterQuery.empty())
		{
			if (ActiveRandomButton)
			{
				ActiveRandomButton->BP_OnPressed();
				ActiveRandomButton->HandleButtonPressed();
				ActiveRandomButton->HandleButtonClicked();
				ActiveRandomButton->BP_OnReleased();
				ActiveRandomButton->HandleButtonReleased();
			}

			customMap = ActiveMapListWidget->GetSelectedCustomMap();

			if ((customMap.mapid == 0 || customMap.MapName.ToWString().empty()) && IsValidLiveObject(SearchWidget))
			{
				SearchWidget->SelectRandomMap();
				customMap = ActiveMapListWidget->GetSelectedCustomMap();
			}
		}

		if (customMap.mapid == 0 || customMap.MapName.ToWString().empty())
		{
			const int chosenIdx = PickRandomIndex(static_cast<int>(candidates.size()));
			SDK::UCMBGlobalMapListEntryWidgetObject* chosenEntry = candidates[static_cast<size_t>(chosenIdx)];
			SDK::UCMBGlobalMapListWidget* GlobalListWidget = SearchWidget->MapListWidget;
			const int32_t realListIndex = FindCommunityEntryListIndex(GlobalListWidget, chosenEntry);

			if (realListIndex >= 0 && IsValidLiveObject(GlobalListWidget) && IsValidLiveObject(GlobalListWidget->MapListView))
			{
				GlobalListWidget->MapListView->SetSelectedIndex(realListIndex);
				GlobalListWidget->MapListView->ScrollIndexIntoView(realListIndex);
			}

			SearchWidget->OnMapClicked(chosenEntry);
			customMap = ActiveMapListWidget->GetSelectedCustomMap();

			if (customMap.mapid == 0 || customMap.MapName.ToWString().empty())
			{
				ActiveMapListWidget->OnCustomMapClicked(chosenEntry);
				customMap = ActiveMapListWidget->GetSelectedCustomMap();
			}
		}

		if (customMap.mapid != 0 && !customMap.MapName.ToWString().empty())
		{
			result.MapName = CleanPlayerNameUtf8(customMap.MapName.ToWString());
			result.CreatorName = CleanPlayerNameUtf8(customMap.CreatorName.ToWString());
			if (result.MapName.empty())
				result.MapName = "Community Map #" + std::to_string(customMap.mapid);

			result.bSuccess = true;
			Logger::Printf("[STAGE 3] Selected Community Map: %s (ID=%d, Creator=%s) <<\n",
				result.MapName.c_str(),
				customMap.mapid,
				result.CreatorName.c_str());
			return result;
		}

		result.ErrorMessage = "No community maps were available or could be selected.";
		return result;
	}

	std::string ClickRandomizeButton()
	{
		ERaceMapCategory currentCategory = ERaceMapCategory::Standard;
		GetCurrentRaceMapCategory(currentCategory);
		const RandomizeMapResult res = RandomizeRaceMap(currentCategory);
		return res.bSuccess ? res.MapName : "";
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