#include "UI/LoadingScreenManager.h"
#include "main.h"
#include "misc.h"

#include <winhttp.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <random>
#include <set>
#include <string>
#include <thread>
#include <unordered_set>
#include <vector>

#pragma comment(lib, "winhttp.lib")

namespace UI_LoadingScreen
{
	namespace
	{
		constexpr size_t kMaxImageBytes = 25u * 1024u * 1024u; // 25 MB safety limit
		constexpr DWORD kResolveTimeoutMs = 10000;
		constexpr DWORD kConnectTimeoutMs = 10000;
		constexpr DWORD kSendTimeoutMs = 10000;
		constexpr DWORD kReceiveTimeoutMs = 15000;
		constexpr auto kTickPollInterval = std::chrono::milliseconds(100);
		constexpr auto kAllFailedBackoff = std::chrono::seconds(15);

		struct DownloadedImage
		{
			std::string Url;
			std::vector<uint8_t> Bytes;
		};

		// Configuration & worker coordination
		std::mutex g_workerMutex;
		std::condition_variable g_workerCv;
		std::thread g_workerThread;
		bool g_initialized = false;
		bool g_enabled = false;
		bool g_workerStarted = false;
		bool g_fetchRequested = false;
		bool g_fetchInFlight = false;
		std::atomic<bool> g_shuttingDown{ false };

		std::vector<std::string> g_imageUrls;
		std::vector<size_t> g_shuffleBag;
		size_t g_lastPickedIndex = static_cast<size_t>(-1);
		std::mt19937 g_rng;

		// Active WinHTTP session handle so BeginShutdown() can abort an in-flight download immediately
		std::mutex g_httpHandleMutex;
		HINTERNET g_activeSessionHandle = nullptr;

		// Ready image handoff from worker thread -> GameThread
		std::mutex g_readyMutex;
		bool g_hasReadyImage = false;
		DownloadedImage g_readyImage{};

		// Retry backoff when all URLs fail (shared between worker & GameThread)
		std::mutex g_backoffMutex;
		std::chrono::steady_clock::time_point g_nextAllowedFetchTime{};
		size_t g_consecutiveDecodeFailures = 0;

		// GameThread-only state
		SDK::UTexture2D* g_activeTexture = nullptr;
		std::string g_activeUrl;
		SDK::UWorld* g_lastObservedWorld = nullptr;
		SDK::UWidgetBlueprintGeneratedClass* g_canonicalLoadingClass = nullptr;
		std::unordered_set<const SDK::UClass*> g_patchedClassesForCurrentTexture;
		bool g_wasLoadingPlaying = false;
		bool g_loggedMissingClassOnce = false;
		std::chrono::steady_clock::time_point g_lastPollTime{};

		std::string ToLowerAscii(std::string s)
		{
			std::transform(s.begin(), s.end(), s.begin(),
				[](unsigned char c) { return static_cast<char>(std::tolower(c)); });
			return s;
		}

		bool IsHttpsUrl(const std::string& url)
		{
			if (url.size() <= 8)
				return false;

			const std::string prefix = ToLowerAscii(url.substr(0, 8));
			return prefix == "https://";
		}

		bool IsSafeReadableObject(const SDK::UObject* obj)
		{
			int32_t d = 0;
			float df = 0.0f;
			if (!obj || !MemoryHelpers::SafeRead4Bytes(reinterpret_cast<uintptr_t>(obj), &d, &df))
				return false;

			const uint32_t flags = static_cast<uint32_t>(obj->Flags);
			constexpr uint32_t kDestroyedFlags =
				static_cast<uint32_t>(SDK::EObjectFlags::BeginDestroyed) |
				static_cast<uint32_t>(SDK::EObjectFlags::FinishDestroyed) |
				static_cast<uint32_t>(SDK::EObjectFlags::MirroredGarbage);

			if ((flags & kDestroyedFlags) != 0)
				return false;

			if (!obj->Class || !MemoryHelpers::SafeRead4Bytes(reinterpret_cast<uintptr_t>(obj->Class), &d, &df))
				return false;

			return true;
		}

		void SetActiveSessionHandle(HINTERNET hSession)
		{
			std::lock_guard<std::mutex> lock(g_httpHandleMutex);
			g_activeSessionHandle = hSession;
		}

		void CloseActiveSessionHandle()
		{
			HINTERNET toClose = nullptr;
			{
				std::lock_guard<std::mutex> lock(g_httpHandleMutex);
				toClose = g_activeSessionHandle;
				g_activeSessionHandle = nullptr;
			}
			if (toClose)
			{
				WinHttpCloseHandle(toClose);
			}
		}

		bool DownloadHttpsBytes(const std::string& url, std::vector<uint8_t>& outBytes, std::string& outError)
		{
			outBytes.clear();
			outError.clear();

			if (g_shuttingDown.load(std::memory_order_acquire))
			{
				outError = "shutting down";
				return false;
			}

			const std::wstring wideUrl = Utf8ToWide(url);
			if (wideUrl.empty())
			{
				outError = "invalid UTF-8 URL";
				return false;
			}

			URL_COMPONENTS urlComp{};
			urlComp.dwStructSize = sizeof(urlComp);
			urlComp.dwSchemeLength = static_cast<DWORD>(-1);
			urlComp.dwHostNameLength = static_cast<DWORD>(-1);
			urlComp.dwUrlPathLength = static_cast<DWORD>(-1);
			urlComp.dwExtraInfoLength = static_cast<DWORD>(-1);

			if (!WinHttpCrackUrl(wideUrl.c_str(), static_cast<DWORD>(wideUrl.size()), 0, &urlComp))
			{
				outError = "WinHttpCrackUrl failed (err=" + std::to_string(GetLastError()) + ")";
				return false;
			}

			if (urlComp.nScheme != INTERNET_SCHEME_HTTPS || urlComp.dwHostNameLength == 0)
			{
				outError = "URL is not a valid HTTPS endpoint";
				return false;
			}

			const std::wstring host(urlComp.lpszHostName, urlComp.dwHostNameLength);
			std::wstring pathAndQuery;
			if (urlComp.dwUrlPathLength > 0)
			{
				pathAndQuery.assign(urlComp.lpszUrlPath, urlComp.dwUrlPathLength);
			}
			else
			{
				pathAndQuery = L"/";
			}
			if (urlComp.dwExtraInfoLength > 0)
			{
				pathAndQuery.append(urlComp.lpszExtraInfo, urlComp.dwExtraInfoLength);
			}

			HINTERNET hSession = WinHttpOpen(
				L"NeuroMarbles-LoadingScreen/1.0",
				WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
				WINHTTP_NO_PROXY_NAME,
				WINHTTP_NO_PROXY_BYPASS,
				0);
			if (!hSession)
			{
				outError = "WinHttpOpen failed (err=" + std::to_string(GetLastError()) + ")";
				return false;
			}

			SetActiveSessionHandle(hSession);

			WinHttpSetTimeouts(hSession, kResolveTimeoutMs, kConnectTimeoutMs, kSendTimeoutMs, kReceiveTimeoutMs);

			DWORD redirectPolicy = WINHTTP_OPTION_REDIRECT_POLICY_DISALLOW_HTTPS_TO_HTTP;
			WinHttpSetOption(hSession, WINHTTP_OPTION_REDIRECT_POLICY, &redirectPolicy, sizeof(redirectPolicy));

			HINTERNET hConnect = WinHttpConnect(hSession, host.c_str(), urlComp.nPort, 0);
			if (!hConnect)
			{
				outError = "WinHttpConnect failed (err=" + std::to_string(GetLastError()) + ")";
				CloseActiveSessionHandle();
				return false;
			}

			HINTERNET hRequest = WinHttpOpenRequest(
				hConnect,
				L"GET",
				pathAndQuery.c_str(),
				nullptr,
				WINHTTP_NO_REFERER,
				WINHTTP_DEFAULT_ACCEPT_TYPES,
				WINHTTP_FLAG_SECURE);
			if (!hRequest)
			{
				outError = "WinHttpOpenRequest failed (err=" + std::to_string(GetLastError()) + ")";
				WinHttpCloseHandle(hConnect);
				CloseActiveSessionHandle();
				return false;
			}

			// Prefer PNG/JPEG/BMP/TGA over WebP when CDNs perform content negotiation
			const wchar_t* acceptHeader = L"Accept: image/png, image/jpeg, image/bmp, image/*;q=0.8\r\n";
			WinHttpAddRequestHeaders(
				hRequest,
				acceptHeader,
				static_cast<DWORD>(-1),
				WINHTTP_ADDREQ_FLAG_ADD | WINHTTP_ADDREQ_FLAG_REPLACE);

			bool bSuccess = false;

			if (!WinHttpSendRequest(hRequest, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0))
			{
				outError = "WinHttpSendRequest failed (err=" + std::to_string(GetLastError()) + ")";
			}
			else if (!WinHttpReceiveResponse(hRequest, nullptr))
			{
				outError = "WinHttpReceiveResponse failed (err=" + std::to_string(GetLastError()) + ")";
			}
			else
			{
				DWORD statusCode = 0;
				DWORD statusSize = sizeof(statusCode);
				if (!WinHttpQueryHeaders(
					hRequest,
					WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
					WINHTTP_HEADER_NAME_BY_INDEX,
					&statusCode,
					&statusSize,
					WINHTTP_NO_HEADER_INDEX))
				{
					outError = "WinHttpQueryHeaders(STATUS_CODE) failed (err=" + std::to_string(GetLastError()) + ")";
				}
				else if (statusCode < 200 || statusCode >= 300)
				{
					outError = "HTTP status " + std::to_string(statusCode);
				}
				else
				{
					std::vector<uint8_t> buffer;
					buffer.reserve(256u * 1024u);

					bool bReadFailed = false;
					while (!g_shuttingDown.load(std::memory_order_acquire))
					{
						DWORD available = 0;
						if (!WinHttpQueryDataAvailable(hRequest, &available))
						{
							outError = "WinHttpQueryDataAvailable failed (err=" + std::to_string(GetLastError()) + ")";
							bReadFailed = true;
							break;
						}

						if (available == 0)
							break;

						if (buffer.size() + available > kMaxImageBytes)
						{
							outError = "image exceeds 25 MB size limit";
							bReadFailed = true;
							break;
						}

						const size_t oldSize = buffer.size();
						buffer.resize(oldSize + available);

						DWORD bytesRead = 0;
						if (!WinHttpReadData(hRequest, buffer.data() + oldSize, available, &bytesRead))
						{
							outError = "WinHttpReadData failed (err=" + std::to_string(GetLastError()) + ")";
							bReadFailed = true;
							break;
						}

						buffer.resize(oldSize + bytesRead);
						if (bytesRead == 0)
							break;
					}

					if (!bReadFailed && !g_shuttingDown.load(std::memory_order_acquire))
					{
						if (buffer.empty())
						{
							outError = "response body is empty";
						}
						else
						{
							outBytes = std::move(buffer);
							bSuccess = true;
						}
					}
				}
			}

			WinHttpCloseHandle(hRequest);
			WinHttpCloseHandle(hConnect);
			CloseActiveSessionHandle();
			return bSuccess;
		}

		// Caller holds no locks needed since g_shuffleBag/g_rng/g_imageUrls are worker-thread-only after Initialize().
		size_t PickNextRandomIndex()
		{
			const size_t count = g_imageUrls.size();
			if (count == 0)
				return 0;
			if (count == 1)
				return 0;

			if (g_shuffleBag.empty())
			{
				g_shuffleBag.resize(count);
				for (size_t i = 0; i < count; ++i)
				{
					g_shuffleBag[i] = i;
				}
				std::shuffle(g_shuffleBag.begin(), g_shuffleBag.end(), g_rng);

				// Avoid repeating the immediately preceding URL across bag refills
				if (g_shuffleBag.back() == g_lastPickedIndex && g_shuffleBag.size() > 1)
				{
					std::swap(g_shuffleBag.back(), g_shuffleBag.front());
				}
			}

			const size_t idx = g_shuffleBag.back();
			g_shuffleBag.pop_back();
			g_lastPickedIndex = idx;
			return idx;
		}

		void RequestNextFetch(bool bRespectBackoff = true)
		{
			if (!g_enabled || g_shuttingDown.load(std::memory_order_acquire))
				return;

			{
				std::lock_guard<std::mutex> readyLock(g_readyMutex);
				if (g_hasReadyImage)
					return;
			}

			if (bRespectBackoff)
			{
				std::lock_guard<std::mutex> lock(g_backoffMutex);
				if (std::chrono::steady_clock::now() < g_nextAllowedFetchTime)
					return;
			}

			{
				std::lock_guard<std::mutex> lock(g_workerMutex);
				if (g_fetchRequested || g_fetchInFlight)
					return;
				g_fetchRequested = true;
			}
			g_workerCv.notify_one();
		}

		void WorkerThreadProc()
		{
			while (!g_shuttingDown.load(std::memory_order_acquire))
			{
				{
					std::unique_lock<std::mutex> lock(g_workerMutex);
					g_workerCv.wait(lock, []()
					{
						return g_shuttingDown.load(std::memory_order_acquire) || g_fetchRequested;
					});

					if (g_shuttingDown.load(std::memory_order_acquire))
						break;

					g_fetchRequested = false;
					g_fetchInFlight = true;
				}

				if (!g_imageUrls.empty())
				{
					const size_t maxAttempts = g_imageUrls.size();
					bool bDownloaded = false;

					for (size_t attempt = 0; attempt < maxAttempts && !g_shuttingDown.load(std::memory_order_acquire); ++attempt)
					{
						const size_t idx = PickNextRandomIndex();
						const std::string& url = g_imageUrls[idx];

						std::vector<uint8_t> bytes;
						std::string error;
						if (DownloadHttpsBytes(url, bytes, error))
						{
							{
								std::lock_guard<std::mutex> readyLock(g_readyMutex);
								g_readyImage.Url = url;
								g_readyImage.Bytes = std::move(bytes);
								g_hasReadyImage = true;
							}
							bDownloaded = true;
							break;
						}

						if (!g_shuttingDown.load(std::memory_order_acquire))
						{
							Logger::Printf("[LoadingScreen] Failed to download %s (%s)\n", url.c_str(), error.c_str());
						}
					}

					if (!bDownloaded && !g_shuttingDown.load(std::memory_order_acquire))
					{
						std::lock_guard<std::mutex> lock(g_backoffMutex);
						g_nextAllowedFetchTime = std::chrono::steady_clock::now() + kAllFailedBackoff;
						Logger::Printf("[LoadingScreen] All %zu configured HTTPS URLs failed to download; backing off %lld seconds.\n",
							g_imageUrls.size(),
							static_cast<long long>(kAllFailedBackoff.count()));
					}
				}

				{
					std::lock_guard<std::mutex> lock(g_workerMutex);
					g_fetchInFlight = false;
				}
			}
		}

		// --- Unreal UMG / LoadingScreen patching helpers (GameThread only) ---

		bool IsTravelLoadingScreenClass(const SDK::UClass* cls)
		{
			if (!IsSafeReadableObject(cls))
				return false;

			if (!cls->IsA(SDK::UWidgetBlueprintGeneratedClass::StaticClass()))
				return false;

			const std::string lowerName = ToLowerAscii(cls->GetName());

			// Strictly exclude login loading screens and Hall loading widgets
			if (lowerName.find("login") != std::string::npos)
				return false;
			if (lowerName.find("hallloading") != std::string::npos)
				return false;

			return lowerName.find("loadingscreen") != std::string::npos;
		}

		bool IsExplicitNonLoginTravelClass(const SDK::UClass* cls)
		{
			if (!IsSafeReadableObject(cls))
				return false;
			if (!cls->IsA(SDK::UWidgetBlueprintGeneratedClass::StaticClass()))
				return false;

			const std::string lowerName = ToLowerAscii(cls->GetName());
			if (lowerName.find("login") != std::string::npos)
				return false;
			if (lowerName.find("hallloading") != std::string::npos)
				return false;

			return true;
		}

		void CollectLoadingImagesFromWidget(
			SDK::UWidget* widget,
			std::unordered_set<const SDK::UWidget*>& visited,
			std::vector<SDK::UImage*>& primaryMatches,
			std::vector<SDK::UImage*>& fallbackMatches,
			int depth = 0)
		{
			if (!widget || depth > 24 || !IsSafeReadableObject(widget))
				return;

			if (!visited.insert(widget).second)
				return;

			if (widget->IsA(SDK::UImage::StaticClass()))
			{
				auto* img = static_cast<SDK::UImage*>(widget);
				const std::string lowerName = ToLowerAscii(img->GetName());

				if (lowerName.find("loadingscreen") != std::string::npos ||
					lowerName.find("loadingimg") != std::string::npos ||
					lowerName.find("background") != std::string::npos)
				{
					primaryMatches.push_back(img);
				}
				else if (lowerName.find("logo") == std::string::npos &&
					lowerName.find("throbber") == std::string::npos &&
					lowerName.find("spinner") == std::string::npos &&
					lowerName.find("icon") == std::string::npos)
				{
					fallbackMatches.push_back(img);
				}
				return;
			}

			if (widget->IsA(SDK::UPanelWidget::StaticClass()))
			{
				auto* panel = static_cast<SDK::UPanelWidget*>(widget);
				const int32_t slotCount = panel->Slots.Num();
				if (slotCount > 0 && slotCount < 512)
				{
					for (int32_t i = 0; i < slotCount; ++i)
					{
						SDK::UPanelSlot* slot = panel->Slots[i];
						if (IsSafeReadableObject(slot) && slot->Content)
						{
							CollectLoadingImagesFromWidget(slot->Content, visited, primaryMatches, fallbackMatches, depth + 1);
						}
					}
				}
				return;
			}

			if (widget->IsA(SDK::UUserWidget::StaticClass()))
			{
				auto* nestedUserWidget = static_cast<SDK::UUserWidget*>(widget);
				if (IsSafeReadableObject(nestedUserWidget->WidgetTree) && nestedUserWidget->WidgetTree->RootWidget)
				{
					CollectLoadingImagesFromWidget(nestedUserWidget->WidgetTree->RootWidget, visited, primaryMatches, fallbackMatches, depth + 1);
				}
			}
		}

		bool PatchWidgetTreeWithTexture(SDK::UWidgetTree* widgetTree, SDK::UTexture2D* texture)
		{
			if (!IsSafeReadableObject(widgetTree) || !widgetTree->RootWidget)
				return false;

			std::unordered_set<const SDK::UWidget*> visited;
			std::vector<SDK::UImage*> primaryMatches;
			std::vector<SDK::UImage*> fallbackMatches;

			CollectLoadingImagesFromWidget(widgetTree->RootWidget, visited, primaryMatches, fallbackMatches);

			auto& targets = !primaryMatches.empty() ? primaryMatches : fallbackMatches;
			if (targets.empty())
				return false;

			bool bPatchedAny = false;
			for (SDK::UImage* img : targets)
			{
				if (!IsSafeReadableObject(img))
					continue;

				if (img->Brush.DrawAs == SDK::ESlateBrushDrawType::NoDrawType)
				{
					img->Brush.DrawAs = SDK::ESlateBrushDrawType::Image;
				}
				img->SetBrushFromTexture(texture, false);
				bPatchedAny = true;
			}

			return bPatchedAny;
		}

		SDK::UMOSLoadingScreenSubsystem* GetLoadingScreenSubsystem(SDK::UWorld* world)
		{
			if (!MemoryHelpers::IsValidLiveUObject(world))
				return nullptr;

			SDK::UClass* subClass = SDK::UMOSLoadingScreenSubsystem::StaticClass();
			if (!subClass)
				return nullptr;

			SDK::UGameInstanceSubsystem* rawSub =
				SDK::USubsystemBlueprintLibrary::GetGameInstanceSubsystem(world, subClass);
			if (!MemoryHelpers::IsValidLiveUObject(rawSub))
				return nullptr;

			return static_cast<SDK::UMOSLoadingScreenSubsystem*>(rawSub);
		}

		SDK::UWidgetBlueprintGeneratedClass* ResolveCanonicalTravelClass(SDK::UMOSLoadingScreenSubsystem* loadingSub)
		{
			if (IsSafeReadableObject(g_canonicalLoadingClass) && IsExplicitNonLoginTravelClass(g_canonicalLoadingClass))
				return g_canonicalLoadingClass;

			g_canonicalLoadingClass = nullptr;

			auto TryAcceptClass = [](SDK::UClass* cls) -> SDK::UWidgetBlueprintGeneratedClass*
			{
				if (IsExplicitNonLoginTravelClass(cls))
					return static_cast<SDK::UWidgetBlueprintGeneratedClass*>(cls);
				return nullptr;
			};

			if (loadingSub)
			{
				if (auto* c = TryAcceptClass(loadingSub->GetLoadingScreenContentWidget().Get()))
				{
					g_canonicalLoadingClass = c;
					return c;
				}
				if (auto* c = TryAcceptClass(loadingSub->LoadingScreenWidgetClass.Get()))
				{
					g_canonicalLoadingClass = c;
					return c;
				}
				if (auto* c = TryAcceptClass(loadingSub->LoadingScreenOverrideClass.Get()))
				{
					g_canonicalLoadingClass = c;
					return c;
				}
			}

			// Fallback: scan already-loaded travel loading screen classes in GObjects
			if (SDK::UObject::GObjects)
			{
				const int32_t objCount = SDK::UObject::GObjects->Num();
				for (int32_t i = 0; i < objCount; ++i)
				{
					if (i >= SDK::UObject::GObjects->Num())
						break;
					SDK::UObject* obj = SDK::UObject::GObjects->GetByIndex(i);
					if (!IsSafeReadableObject(obj))
						continue;
					if (obj->IsA(SDK::UWidgetBlueprintGeneratedClass::StaticClass()))
					{
						auto* cls = static_cast<SDK::UClass*>(obj);
						if (IsTravelLoadingScreenClass(cls))
						{
							g_canonicalLoadingClass = static_cast<SDK::UWidgetBlueprintGeneratedClass*>(cls);
							return g_canonicalLoadingClass;
						}
					}
				}
			}

			// Last resort: load DefaultLoadingScreen (or first RandomLoadingScreens entry) from UMOSLoadingScreenSettings
			SDK::UMOSLoadingScreenSettings* settings = SDK::UMOSLoadingScreenSettings::GetDefaultObj();
			if (IsSafeReadableObject(settings))
			{
				if (SDK::UClass* loaded = SDK::UKismetSystemLibrary::LoadClassAsset_Blocking(settings->DefaultLoadingScreen))
				{
					if (auto* c = TryAcceptClass(loaded))
					{
						g_canonicalLoadingClass = c;
						return c;
					}
				}

				const int32_t randomCount = settings->RandomLoadingScreens.Num();
				for (int32_t i = 0; i < randomCount; ++i)
				{
					if (SDK::UClass* loaded = SDK::UKismetSystemLibrary::LoadClassAsset_Blocking(settings->RandomLoadingScreens[i]))
					{
						if (auto* c = TryAcceptClass(loaded))
						{
							g_canonicalLoadingClass = c;
							return c;
						}
					}
				}
			}

			return nullptr;
		}

		int ApplyTextureToTravelLoadingScreens(
			SDK::UMOSLoadingScreenSubsystem* loadingSub,
			SDK::UTexture2D* texture,
			bool bResetPatchedSet)
		{
			if (!loadingSub || !MemoryHelpers::IsValidLiveUObject(texture))
				return 0;

			if (bResetPatchedSet)
			{
				g_patchedClassesForCurrentTexture.clear();
			}

			std::set<SDK::UWidgetBlueprintGeneratedClass*> targetClasses;

			// 1. Pin one canonical travel loading screen class so SetRandomLoadingScreen() / per-map
			//    overrides cannot swap to an unpatched W_LoadingScreen_* class right before LoadMap.
			if (auto* canonical = ResolveCanonicalTravelClass(loadingSub))
			{
				targetClasses.insert(canonical);

				if (loadingSub->LoadingScreenOverrideClass.Get() != canonical)
				{
					loadingSub->LoadingScreenOverrideClass = canonical;
				}
				if (loadingSub->LoadingScreenWidgetClass.Get() != canonical)
				{
					loadingSub->SetLoadingScreenContentWidget(canonical);
				}
			}

			// 2. Also include whatever the subsystem currently points to (if non-Login)
			auto AddIfTravelClass = [&targetClasses](SDK::UClass* cls)
			{
				if (IsExplicitNonLoginTravelClass(cls))
				{
					targetClasses.insert(static_cast<SDK::UWidgetBlueprintGeneratedClass*>(cls));
				}
			};
			AddIfTravelClass(loadingSub->GetLoadingScreenContentWidget().Get());
			AddIfTravelClass(loadingSub->LoadingScreenWidgetClass.Get());
			AddIfTravelClass(loadingSub->LoadingScreenOverrideClass.Get());

			// 3. Scan GObjects for ALL loaded travel loading screen classes AND live widget instances
			std::vector<SDK::UUserWidget*> liveTravelWidgets;
			if (SDK::UObject::GObjects)
			{
				const int32_t objCount = SDK::UObject::GObjects->Num();
				for (int32_t i = 0; i < objCount; ++i)
				{
					if (i >= SDK::UObject::GObjects->Num())
						break;

					SDK::UObject* obj = SDK::UObject::GObjects->GetByIndex(i);
					if (!IsSafeReadableObject(obj))
						continue;

					if (obj->IsA(SDK::UWidgetBlueprintGeneratedClass::StaticClass()))
					{
						auto* cls = static_cast<SDK::UClass*>(obj);
						if (IsTravelLoadingScreenClass(cls))
						{
							targetClasses.insert(static_cast<SDK::UWidgetBlueprintGeneratedClass*>(cls));
						}
					}
					else if (MemoryHelpers::IsValidLiveUObject(obj) && obj->IsA(SDK::UUserWidget::StaticClass()))
					{
						if (IsTravelLoadingScreenClass(obj->Class) ||
							(g_canonicalLoadingClass && obj->Class == g_canonicalLoadingClass))
						{
							liveTravelWidgets.push_back(static_cast<SDK::UUserWidget*>(obj));
						}
					}
				}
			}

			int patchedTemplates = 0;
			for (SDK::UWidgetBlueprintGeneratedClass* cls : targetClasses)
			{
				if (!IsSafeReadableObject(cls))
					continue;
				if (PatchWidgetTreeWithTexture(cls->WidgetTree, texture))
				{
					g_patchedClassesForCurrentTexture.insert(cls);
					++patchedTemplates;
				}
			}

			int patchedLive = 0;
			for (SDK::UUserWidget* widget : liveTravelWidgets)
			{
				if (!MemoryHelpers::IsValidLiveUObject(widget))
					continue;
				if (PatchWidgetTreeWithTexture(widget->WidgetTree, texture))
				{
					++patchedLive;
				}
			}

			return patchedTemplates + patchedLive;
		}
	} // namespace

	void Initialize()
	{
		if (g_initialized)
			return;

		g_initialized = true;
		g_shuttingDown.store(false, std::memory_order_release);

		const bool bConfigEnabled = (GetConfigInt("LoadingScreenEnabled", 1) != 0);
		if (!bConfigEnabled)
		{
			g_enabled = false;
			Logger::Printf("[LoadingScreen] Disabled by config (LoadingScreenEnabled = 0).\n");
			return;
		}

		const std::vector<std::string> rawUrls = GetConfigStringList("LoadingScreenImages", "");
		g_imageUrls.clear();
		for (const std::string& url : rawUrls)
		{
			if (IsHttpsUrl(url))
			{
				g_imageUrls.push_back(url);
			}
			else
			{
				Logger::Printf("[LoadingScreen] Ignoring non-HTTPS URL in LoadingScreenImages: %s\n", url.c_str());
			}
		}

		if (g_imageUrls.empty())
		{
			g_enabled = false;
			Logger::Printf("[LoadingScreen] No valid HTTPS URLs configured in LoadingScreenImages; using default game loading screens.\n");
			return;
		}

		std::random_device rd;
		g_rng.seed(rd());
		g_shuffleBag.clear();
		g_lastPickedIndex = static_cast<size_t>(-1);
		g_enabled = true;

		Logger::Printf("[LoadingScreen] Initialized with %zu HTTPS image URL(s) for map/travel loading screens.\n", g_imageUrls.size());

		{
			std::lock_guard<std::mutex> lock(g_workerMutex);
			g_fetchRequested = true; // Pre-fetch first random image right away
		}
		g_workerThread = std::thread(&WorkerThreadProc);
		g_workerStarted = true;
	}

	void BeginShutdown()
	{
		g_shuttingDown.store(true, std::memory_order_release);
		CloseActiveSessionHandle();
		g_workerCv.notify_all();
	}

	void Shutdown()
	{
		BeginShutdown();

		if (g_workerStarted && g_workerThread.joinable())
		{
			g_workerThread.join();
		}
		g_workerStarted = false;

		{
			std::lock_guard<std::mutex> lock(g_readyMutex);
			g_hasReadyImage = false;
			g_readyImage = {};
		}

		{
			std::lock_guard<std::mutex> lock(g_workerMutex);
			g_fetchRequested = false;
			g_fetchInFlight = false;
		}
		{
			std::lock_guard<std::mutex> lock(g_backoffMutex);
			g_consecutiveDecodeFailures = 0;
			g_nextAllowedFetchTime = {};
		}

		g_imageUrls.clear();
		g_shuffleBag.clear();
		g_lastPickedIndex = static_cast<size_t>(-1);
		g_activeTexture = nullptr;
		g_activeUrl.clear();
		g_lastObservedWorld = nullptr;
		g_canonicalLoadingClass = nullptr;
		g_patchedClassesForCurrentTexture.clear();
		g_wasLoadingPlaying = false;
		g_loggedMissingClassOnce = false;
		g_enabled = false;
		g_initialized = false;
	}

	void Tick()
	{
		if (!g_enabled || g_shuttingDown.load(std::memory_order_acquire))
			return;

		// 1. Check if a newly downloaded HTTPS image is ready to decode on the GameThread
		bool bHasPendingDownload = false;
		{
			std::lock_guard<std::mutex> lock(g_readyMutex);
			bHasPendingDownload = g_hasReadyImage;
		}

		const auto now = std::chrono::steady_clock::now();
		if (!bHasPendingDownload && (now - g_lastPollTime) < kTickPollInterval)
			return;
		g_lastPollTime = now;

		SDK::UWorld* world = SDK::UWorld::GetWorld();
		if (!MemoryHelpers::IsValidLiveUObject(world))
			return;

		SDK::UMOSLoadingScreenSubsystem* loadingSub = GetLoadingScreenSubsystem(world);
		if (!loadingSub)
			return;

		if (bHasPendingDownload)
		{
			DownloadedImage downloaded{};
			{
				std::lock_guard<std::mutex> lock(g_readyMutex);
				if (g_hasReadyImage)
				{
					downloaded = std::move(g_readyImage);
					g_hasReadyImage = false;
				}
			}

			if (!downloaded.Bytes.empty())
			{
				SDK::TArray<SDK::uint8> bufferView(
					downloaded.Bytes.data(),
					static_cast<SDK::int32>(downloaded.Bytes.size()),
					static_cast<SDK::int32>(downloaded.Bytes.size()));

				SDK::UTexture2D* importedTex = SDK::UKismetRenderingLibrary::ImportBufferAsTexture2D(world, bufferView);
				if (MemoryHelpers::IsValidLiveUObject(importedTex))
				{
					const int patchedCount = ApplyTextureToTravelLoadingScreens(loadingSub, importedTex, true);
					if (patchedCount > 0)
					{
						g_activeTexture = importedTex;
						g_activeUrl = downloaded.Url;
						g_loggedMissingClassOnce = false;
						{
							std::lock_guard<std::mutex> lock(g_backoffMutex);
							g_consecutiveDecodeFailures = 0;
						}
						Logger::Printf("[LoadingScreen] Armed travel loading screen (%d target(s)) with %s (%.1f KB)\n",
							patchedCount,
							g_activeUrl.c_str(),
							static_cast<double>(downloaded.Bytes.size()) / 1024.0);
					}
					else
					{
						if (!g_loggedMissingClassOnce)
						{
							g_loggedMissingClassOnce = true;
							Logger::Printf("[LoadingScreen] Warning: No travel loading screen widget class found yet; will retry.\n");
						}
						// Keep texture around and retry applying on subsequent ticks while world/subsystem finishes initializing
						g_activeTexture = importedTex;
						g_activeUrl = downloaded.Url;
					}
				}
				else
				{
					Logger::Printf("[LoadingScreen] Failed to decode image from %s (%zu bytes; ensure direct PNG/JPG/BMP/TGA link)\n",
						downloaded.Url.c_str(),
						downloaded.Bytes.size());

					bool bShouldRetryNow = true;
					{
						std::lock_guard<std::mutex> lock(g_backoffMutex);
						++g_consecutiveDecodeFailures;
						if (g_consecutiveDecodeFailures >= g_imageUrls.size())
						{
							g_consecutiveDecodeFailures = 0;
							g_nextAllowedFetchTime = now + kAllFailedBackoff;
							bShouldRetryNow = false;
							Logger::Printf("[LoadingScreen] All configured HTTPS images failed to decode; backing off %lld seconds.\n",
								static_cast<long long>(kAllFailedBackoff.count()));
						}
					}
					if (bShouldRetryNow)
					{
						RequestNextFetch(false);
					}
				}
			}
		}

		// 2. Monitor travel / loading screen transitions to rotate images & keep any newly loaded classes patched
		const bool bPlayingNow = loadingSub->IsMovieOrLoadingScreenPlaying();
		const bool bLoadingJustFinished = (g_wasLoadingPlaying && !bPlayingNow);
		const bool bWorldChanged = (g_lastObservedWorld != nullptr && world != g_lastObservedWorld);
		g_wasLoadingPlaying = bPlayingNow;
		g_lastObservedWorld = world;

		const bool bActiveTextureAlive = MemoryHelpers::IsValidLiveUObject(g_activeTexture);

		if (bActiveTextureAlive && !bPlayingNow)
		{
			// Ensure our canonical override and any newly switched travel loading screen class stay patched
			SDK::UClass* currentContentClass = loadingSub->GetLoadingScreenContentWidget().Get();
			const bool bNeedReapply =
				g_patchedClassesForCurrentTexture.empty() ||
				(IsExplicitNonLoginTravelClass(currentContentClass) &&
					g_patchedClassesForCurrentTexture.find(currentContentClass) == g_patchedClassesForCurrentTexture.end()) ||
				(g_canonicalLoadingClass != nullptr && loadingSub->LoadingScreenOverrideClass.Get() != g_canonicalLoadingClass);

			if (bNeedReapply)
			{
				ApplyTextureToTravelLoadingScreens(loadingSub, g_activeTexture, false);
			}
		}

		// After a map/travel load completes (or if GC collected our texture), pre-fetch the next random HTTPS image
		if (bLoadingJustFinished || bWorldChanged || !bActiveTextureAlive)
		{
			if (!bActiveTextureAlive)
			{
				g_activeTexture = nullptr;
				g_patchedClassesForCurrentTexture.clear();
			}
			RequestNextFetch(true);
		}
	}
}
