#include "Audio/RadioPlayer.h"
#include "Core/Common.h"
#include "Core/Utils.h"
#include "Gamemodes/GameModes.h"

#include <objbase.h>
#include <oleauto.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <mfapi.h>
#include <mfmediaengine.h>
#include <mferror.h>
#include <wrl/client.h>

#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <queue>
#include <thread>

namespace Audio_Radio
{
	namespace
	{
		struct PendingSwitchState
		{
			bool bActive = false;
			uint64_t RequestId = 0;
			RadioStation TargetStation{};
			PendingAction Action{};
			std::chrono::steady_clock::time_point Deadline{};
		};

		enum class EWorkerCmdType
		{
			Open,
			PlayIfCurrent,
			Stop,
			Exit
		};

		struct WorkerCommand
		{
			EWorkerCmdType Type = EWorkerCmdType::Stop;
			uint64_t RequestId = 0;
			std::string Url;
			float Volume = 0.35f;
		};

		enum class EEngineEventType
		{
			Playing,
			Error,
			Ended
		};

		struct EngineEvent
		{
			EEngineEventType Type = EEngineEventType::Error;
			uint64_t Generation = 0;
			std::string Message;
		};

		// Configuration & public state (protected by g_stateMutex for cross-thread getters)
		std::mutex g_stateMutex;
		bool g_initialized = false;
		bool g_radioEnabled = true;
		float g_radioVolume = 0.35f;
		int g_radioCooldownSeconds = 15;
		std::vector<RadioStation> g_stations;

		bool g_radioPlaying = false;
		RadioStation g_activeStation{};
		uint64_t g_activeRequestId = 0;
		uint64_t g_nextRequestId = 1;

		// GameThread-only state (with atomic flag for cross-thread shutdown check)
		PendingSwitchState g_pendingSwitch{};
		std::atomic<bool> g_hasSavedOriginalMusicVolume{ false };
		float g_savedOriginalMusicVolume = 1.0f;
		SDK::UWorld* g_lastObservedWorld = nullptr;
		std::chrono::steady_clock::time_point g_nextVolumeVerifyTime{};
		std::atomic<bool> g_restoreMusicRequested{ false };

		// Worker thread & event queue state
		std::mutex g_workerMutex;
		std::condition_variable g_workerCv;
		std::queue<WorkerCommand> g_workerQueue;
		std::thread g_workerThread;
		bool g_workerStarted = false;

		std::mutex g_eventMutex;
		std::queue<EngineEvent> g_eventQueue;
		std::atomic<uint64_t> g_currentStreamGen{ 0 };

		std::string TrimWhitespace(const std::string& input)
		{
			const size_t first = input.find_first_not_of(" \t\r\n");
			if (first == std::string::npos)
				return {};
			const size_t last = input.find_last_not_of(" \t\r\n");
			return input.substr(first, last - first + 1);
		}

		bool EqualsIgnoreCase(const std::string& a, const std::string& b)
		{
			if (a.size() != b.size())
				return false;
			for (size_t i = 0; i < a.size(); ++i)
			{
				if (std::tolower(static_cast<unsigned char>(a[i])) !=
					std::tolower(static_cast<unsigned char>(b[i])))
				{
					return false;
				}
			}
			return true;
		}

		bool StartsWithIgnoreCase(const std::string& str, const char* prefix)
		{
			if (!prefix)
				return false;
			const size_t prefixLen = std::strlen(prefix);
			if (str.size() < prefixLen)
				return false;
			for (size_t i = 0; i < prefixLen; ++i)
			{
				if (std::tolower(static_cast<unsigned char>(str[i])) !=
					std::tolower(static_cast<unsigned char>(prefix[i])))
				{
					return false;
				}
			}
			return true;
		}

		size_t FindIgnoreCase(const std::string& haystack, const char* needle)
		{
			if (!needle || needle[0] == '\0')
				return std::string::npos;
			const size_t needleLen = std::strlen(needle);
			if (haystack.size() < needleLen)
				return std::string::npos;

			for (size_t i = 0; i <= haystack.size() - needleLen; ++i)
			{
				bool match = true;
				for (size_t j = 0; j < needleLen; ++j)
				{
					if (std::tolower(static_cast<unsigned char>(haystack[i + j])) !=
						std::tolower(static_cast<unsigned char>(needle[j])))
					{
						match = false;
						break;
					}
				}
				if (match)
					return i;
			}
			return std::string::npos;
		}

		bool IsValidStreamUrl(const std::string& url)
		{
			if (!StartsWithIgnoreCase(url, "http://") && !StartsWithIgnoreCase(url, "https://"))
				return false;

			const size_t schemeEnd = url.find("://");
			if (schemeEnd == std::string::npos || schemeEnd + 3 >= url.size())
				return false;

			for (unsigned char ch : url)
			{
				if (std::isspace(ch) || ch < 0x20 || ch == 0x7F)
					return false;
			}
			return true;
		}

		bool ParseStationEntry(const std::string& token, RadioStation& outStation)
		{
			const std::string trimmed = TrimWhitespace(token);
			if (trimmed.empty())
				return false;

			size_t sepPos = trimmed.find('|');
			if (sepPos == std::string::npos)
			{
				sepPos = trimmed.find('=');
			}
			if (sepPos == std::string::npos)
			{
				const size_t httpPos = FindIgnoreCase(trimmed, ":http://");
				const size_t httpsPos = FindIgnoreCase(trimmed, ":https://");
				if (httpPos != std::string::npos && (httpsPos == std::string::npos || httpPos < httpsPos))
					sepPos = httpPos;
				else if (httpsPos != std::string::npos)
					sepPos = httpsPos;
			}

			if (sepPos == std::string::npos || sepPos == 0 || sepPos + 1 >= trimmed.size())
				return false;

			const std::string name = TrimWhitespace(trimmed.substr(0, sepPos));
			const std::string url = TrimWhitespace(trimmed.substr(sepPos + 1));

			if (name.empty() || name.size() > 64)
				return false;

			if (EqualsIgnoreCase(name, "game_music") ||
				EqualsIgnoreCase(name, "off") ||
				EqualsIgnoreCase(name, "none"))
			{
				Logger::Printf("[Radio] Ignoring reserved station name '%s' in config.txt.\n", name.c_str());
				return false;
			}

			if (!IsValidStreamUrl(url))
			{
				Logger::Printf("[Radio] Ignoring station '%s' with invalid stream URL '%s'.\n", name.c_str(), url.c_str());
				return false;
			}

			outStation.Name = name;
			outStation.Url = url;
			return true;
		}

		void ClearRadioCooldown()
		{
			std::lock_guard<std::mutex> cdLock(GetGlobalCooldownsMutex());
			GetGlobalCooldowns().erase("radio_cooldown");
		}

		std::string FormatChoicesListUnlocked()
		{
			std::string result;
			for (size_t i = 0; i < g_stations.size(); ++i)
			{
				if (!result.empty())
					result += ", ";
				result += g_stations[i].Name;
			}
			if (!result.empty())
				result += ", ";
			result += "game_music";
			return result;
		}

		void PushEngineEvent(EEngineEventType type, uint64_t gen, std::string msg = {})
		{
			if (gen == 0)
				return;

			std::lock_guard<std::mutex> lock(g_eventMutex);
			g_eventQueue.push(EngineEvent{ type, gen, std::move(msg) });
		}

		void EnqueueWorkerCommand(WorkerCommand cmd)
		{
			{
				std::lock_guard<std::mutex> lock(g_workerMutex);
				if (!g_workerStarted)
					return;
				g_workerQueue.push(std::move(cmd));
			}
			g_workerCv.notify_one();
		}

		std::string DescribeMediaEngineError(DWORD_PTR errCode, DWORD hrParam)
		{
			std::string base;
			switch (static_cast<MF_MEDIA_ENGINE_ERR>(errCode))
			{
			case MF_MEDIA_ENGINE_ERR_ABORTED:
				base = "playback aborted";
				break;
			case MF_MEDIA_ENGINE_ERR_NETWORK:
				base = "network connection error";
				break;
			case MF_MEDIA_ENGINE_ERR_DECODE:
				base = "audio decode error";
				break;
			case MF_MEDIA_ENGINE_ERR_SRC_NOT_SUPPORTED:
				base = "stream format or URL not supported";
				break;
			case MF_MEDIA_ENGINE_ERR_ENCRYPTED:
				base = "encrypted stream not supported";
				break;
			default:
				base = "unknown media error";
				break;
			}

			if (hrParam != 0)
			{
				char buf[32]{};
				snprintf(buf, sizeof(buf), " (0x%08lX)", static_cast<unsigned long>(hrParam));
				base += buf;
			}
			return base;
		}

		class RadioNotifyCallback final : public IMFMediaEngineNotify
		{
		public:
			RadioNotifyCallback() = default;
			~RadioNotifyCallback() = default;

			void Detach()
			{
				m_detached.store(true, std::memory_order_release);
			}

			HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override
			{
				if (!ppv)
					return E_POINTER;

				if (riid == __uuidof(IUnknown) || riid == __uuidof(IMFMediaEngineNotify))
				{
					*ppv = static_cast<IMFMediaEngineNotify*>(this);
					AddRef();
					return S_OK;
				}

				*ppv = nullptr;
				return E_NOINTERFACE;
			}

			ULONG STDMETHODCALLTYPE AddRef() override
			{
				return m_refCount.fetch_add(1, std::memory_order_relaxed) + 1;
			}

			ULONG STDMETHODCALLTYPE Release() override
			{
				const ULONG count = m_refCount.fetch_sub(1, std::memory_order_acq_rel) - 1;
				if (count == 0)
					delete this;
				return count;
			}

			HRESULT STDMETHODCALLTYPE EventNotify(DWORD event, DWORD_PTR param1, DWORD param2) override
			{
				if (m_detached.load(std::memory_order_acquire))
					return S_OK;

				const uint64_t gen = g_currentStreamGen.load(std::memory_order_acquire);
				if (gen == 0)
					return S_OK;

				switch (event)
				{
				case MF_MEDIA_ENGINE_EVENT_CANPLAY:
					EnqueueWorkerCommand(WorkerCommand{ EWorkerCmdType::PlayIfCurrent, gen, {}, 0.0f });
					break;

				case MF_MEDIA_ENGINE_EVENT_PLAYING:
					PushEngineEvent(EEngineEventType::Playing, gen);
					break;

				case MF_MEDIA_ENGINE_EVENT_ERROR:
					PushEngineEvent(EEngineEventType::Error, gen, DescribeMediaEngineError(param1, param2));
					break;

				case MF_MEDIA_ENGINE_EVENT_ENDED:
					PushEngineEvent(EEngineEventType::Ended, gen, "stream ended");
					break;

				default:
					break;
				}

				return S_OK;
			}

		private:
			std::atomic<ULONG> m_refCount{ 1 };
			std::atomic<bool> m_detached{ false };
		};

		void WorkerThreadMain()
		{
			HRESULT hrCom = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
			const bool bNeedCoUninit = (hrCom == S_OK || hrCom == S_FALSE);
			if (FAILED(hrCom) && hrCom != RPC_E_CHANGED_MODE)
			{
				Logger::Printf("[Radio] CoInitializeEx failed on worker thread (hr=0x%08lX).\n", static_cast<unsigned long>(hrCom));
			}

			const HRESULT hrMf = MFStartup(MF_VERSION, MFSTARTUP_FULL);
			const bool bNeedMfShutdown = SUCCEEDED(hrMf);
			if (FAILED(hrMf))
			{
				Logger::Printf("[Radio] MFStartup failed (hr=0x%08lX).\n", static_cast<unsigned long>(hrMf));
			}

			Microsoft::WRL::ComPtr<RadioNotifyCallback> notify;
			Microsoft::WRL::ComPtr<IMFMediaEngine> mediaEngine;
			bool bEngineReady = false;

			if (bNeedMfShutdown)
			{
				notify.Attach(new RadioNotifyCallback());

				Microsoft::WRL::ComPtr<IMFMediaEngineClassFactory> factory;
				HRESULT hr = CoCreateInstance(
					CLSID_MFMediaEngineClassFactory,
					nullptr,
					CLSCTX_INPROC_SERVER,
					IID_PPV_ARGS(&factory));

				if (SUCCEEDED(hr) && factory)
				{
					Microsoft::WRL::ComPtr<IMFAttributes> attrs;
					hr = MFCreateAttributes(&attrs, 3);
					if (SUCCEEDED(hr) && attrs)
					{
						attrs->SetUnknown(MF_MEDIA_ENGINE_CALLBACK, static_cast<IMFMediaEngineNotify*>(notify.Get()));
						attrs->SetUINT32(MF_MEDIA_ENGINE_AUDIO_CATEGORY, AudioCategory_GameMedia);
						attrs->SetUINT32(MF_MEDIA_ENGINE_AUDIO_ENDPOINT_ROLE, eMultimedia);

						hr = factory->CreateInstance(MF_MEDIA_ENGINE_AUDIOONLY, attrs.Get(), &mediaEngine);
						if (SUCCEEDED(hr) && mediaEngine)
						{
							bEngineReady = true;
							Logger::Printf("[Radio] Windows Media Foundation IMFMediaEngine initialized.\n");
						}
						else
						{
							Logger::Printf("[Radio] IMFMediaEngineClassFactory::CreateInstance failed (hr=0x%08lX).\n",
								static_cast<unsigned long>(hr));
						}
					}
					else
					{
						Logger::Printf("[Radio] MFCreateAttributes failed (hr=0x%08lX).\n", static_cast<unsigned long>(hr));
					}
				}
				else
				{
					Logger::Printf("[Radio] CoCreateInstance(CLSID_MFMediaEngineClassFactory) failed (hr=0x%08lX).\n",
						static_cast<unsigned long>(hr));
				}
			}

			while (true)
			{
				WorkerCommand cmd;
				{
					std::unique_lock<std::mutex> lock(g_workerMutex);
					g_workerCv.wait(lock, []()
						{
							return !g_workerQueue.empty();
						});
					cmd = std::move(g_workerQueue.front());
					g_workerQueue.pop();
				}

				if (cmd.Type == EWorkerCmdType::Exit)
				{
					break;
				}

				if (cmd.Type == EWorkerCmdType::Stop)
				{
					if (cmd.RequestId == 0 || g_currentStreamGen.load(std::memory_order_acquire) == cmd.RequestId)
					{
						g_currentStreamGen.store(0, std::memory_order_release);
						if (bEngineReady && mediaEngine)
						{
							mediaEngine->Pause();
							mediaEngine->SetSource(nullptr);
						}
					}
					continue;
				}

				if (cmd.Type == EWorkerCmdType::PlayIfCurrent)
				{
					if (bEngineReady && mediaEngine &&
						g_currentStreamGen.load(std::memory_order_acquire) == cmd.RequestId)
					{
						const HRESULT hrPlay = mediaEngine->Play();
						if (FAILED(hrPlay))
						{
							g_currentStreamGen.store(0, std::memory_order_release);
							char buf[64]{};
							snprintf(buf, sizeof(buf), "Play() failed (0x%08lX)", static_cast<unsigned long>(hrPlay));
							PushEngineEvent(EEngineEventType::Error, cmd.RequestId, buf);
						}
					}
					continue;
				}

				if (cmd.Type == EWorkerCmdType::Open)
				{
					if (!bEngineReady || !mediaEngine)
					{
						PushEngineEvent(EEngineEventType::Error, cmd.RequestId, "Media Foundation audio engine unavailable");
						continue;
					}

					// Ignore events from any previous source while tearing it down
					g_currentStreamGen.store(0, std::memory_order_release);
					mediaEngine->Pause();
					mediaEngine->SetSource(nullptr);

					const std::wstring wideUrl = Utf8ToWide(cmd.Url);
					if (wideUrl.empty())
					{
						PushEngineEvent(EEngineEventType::Error, cmd.RequestId, "invalid UTF-8 stream URL");
						continue;
					}

					BSTR bstrUrl = SysAllocString(wideUrl.c_str());
					if (!bstrUrl)
					{
						PushEngineEvent(EEngineEventType::Error, cmd.RequestId, "failed to allocate stream URL");
						continue;
					}

					mediaEngine->SetVolume(static_cast<double>(cmd.Volume));
					mediaEngine->SetAutoPlay(TRUE);
					g_currentStreamGen.store(cmd.RequestId, std::memory_order_release);

					const HRESULT hrSource = mediaEngine->SetSource(bstrUrl);
					SysFreeString(bstrUrl);

					if (FAILED(hrSource))
					{
						g_currentStreamGen.store(0, std::memory_order_release);
						char buf[64]{};
						snprintf(buf, sizeof(buf), "SetSource failed (0x%08lX)", static_cast<unsigned long>(hrSource));
						PushEngineEvent(EEngineEventType::Error, cmd.RequestId, buf);
					}
				}
			}

			g_currentStreamGen.store(0, std::memory_order_release);
			if (notify)
			{
				notify->Detach();
			}
			if (mediaEngine)
			{
				mediaEngine->Pause();
				mediaEngine->SetSource(nullptr);
				mediaEngine->Shutdown();
				mediaEngine.Reset();
			}
			notify.Reset();

			if (bNeedMfShutdown)
			{
				MFShutdown();
			}
			if (bNeedCoUninit)
			{
				CoUninitialize();
			}
		}

		bool EnsureWorkerStarted()
		{
			std::lock_guard<std::mutex> lock(g_workerMutex);
			if (g_workerStarted)
				return true;

			try
			{
				g_workerStarted = true;
				g_workerThread = std::thread(WorkerThreadMain);
				return true;
			}
			catch (const std::exception& e)
			{
				g_workerStarted = false;
				Logger::Printf("[Radio] Failed to spawn Media Foundation worker thread: %s\n", e.what());
				return false;
			}
		}

		SDK::UMOSSettingsLocal* FindMOSSettingsLocal()
		{
			SDK::UClass* settingsClass = SDK::UMOSSettingsLocal::StaticClass();
			if (!settingsClass)
				return nullptr;

			SDK::UWorld* world = SDK::UWorld::GetWorld();
			int32_t d = 0;
			float df = 0.0f;
			if (world && MemoryHelpers::SafeRead4Bytes(reinterpret_cast<uintptr_t>(world), &d, &df) &&
				MemoryHelpers::IsValidLiveUObject(world))
			{
				SDK::UGameInstance* gameInstance = world->OwningGameInstance;
				if (MemoryHelpers::IsValidLiveUObject(gameInstance) && gameInstance->LocalPlayers.Num() > 0)
				{
					SDK::ULocalPlayer* localPlayer = gameInstance->LocalPlayers[0];
					SDK::UClass* mosLpClass = SDK::UMOSLocalPlayer::StaticClass();
					if (mosLpClass && MemoryHelpers::IsValidLiveUObject(localPlayer) && localPlayer->IsA(mosLpClass))
					{
						SDK::UMOSSettingsLocal* localSettings = static_cast<SDK::UMOSLocalPlayer*>(localPlayer)->GetLocalSettings();
						if (MemoryHelpers::IsValidLiveUObject(localSettings) && localSettings->IsA(settingsClass))
						{
							return localSettings;
						}
					}
				}
			}

			SDK::UGameUserSettings* userSettings = SDK::UGameUserSettings::GetGameUserSettings();
			if (MemoryHelpers::IsValidLiveUObject(userSettings) && userSettings->IsA(settingsClass))
			{
				return static_cast<SDK::UMOSSettingsLocal*>(userSettings);
			}

			return nullptr;
		}

		void MuteGameMusicOnGameThread()
		{
			SDK::UMOSSettingsLocal* settings = FindMOSSettingsLocal();
			if (!settings)
			{
				Logger::Printf("[Radio] Warning: Could not find UMOSSettingsLocal to mute in-game music.\n");
				return;
			}

			if (!g_hasSavedOriginalMusicVolume)
			{
				float currentVol = settings->GetMusicVolume();
				if (!std::isfinite(currentVol) || currentVol < 0.0f)
					currentVol = 0.0f;
				else if (currentVol > 1.0f)
					currentVol = 1.0f;

				g_savedOriginalMusicVolume = currentVol;
				g_hasSavedOriginalMusicVolume = true;
				Logger::Printf("[Radio] Saved original UE MusicVolume: %.2f\n", g_savedOriginalMusicVolume);
			}

			if (settings->GetMusicVolume() > 0.001f)
			{
				settings->SetMusicVolume(0.0f);
			}

			g_lastObservedWorld = SDK::UWorld::GetWorld();
			g_nextVolumeVerifyTime = std::chrono::steady_clock::now() + std::chrono::milliseconds(500);
		}

		void SetActiveRadioState(bool bPlaying, const RadioStation& station, uint64_t requestId)
		{
			std::lock_guard<std::mutex> lock(g_stateMutex);
			g_radioPlaying = bPlaying;
			g_activeStation = bPlaying ? station : RadioStation{};
			g_activeRequestId = bPlaying ? requestId : 0;
		}

		bool TryResolveStationChoiceLocked(const std::string& stationName, RadioStation& outStation, bool& outIsGameMusic)
		{
			if (EqualsIgnoreCase(stationName, "game_music"))
			{
				outIsGameMusic = true;
				outStation = {};
				return true;
			}

			for (const auto& station : g_stations)
			{
				if (EqualsIgnoreCase(station.Name, stationName))
				{
					outIsGameMusic = false;
					outStation = station;
					return true;
				}
			}

			outIsGameMusic = false;
			return false;
		}
	}

	void Initialize()
	{
		std::lock_guard<std::mutex> lock(g_stateMutex);
		if (g_initialized)
			return;

		g_radioEnabled = (GetConfigInt("RadioEnabled", 1) != 0);

		float volume = GetConfigFloat("RadioVolume", 0.35f);
		if (!std::isfinite(volume))
			volume = 0.35f;
		if (volume < 0.05f)
			volume = 0.05f;
		else if (volume > 1.0f)
			volume = 1.0f;
		g_radioVolume = volume;

		int cooldown = GetConfigInt("RadioCooldown", 15);
		if (cooldown < 0)
			cooldown = 0;
		g_radioCooldownSeconds = cooldown;

		g_stations.clear();
		const std::vector<std::string> entries = GetConfigStringList("RadioStations", "");
		for (const auto& entry : entries)
		{
			RadioStation parsed{};
			if (!ParseStationEntry(entry, parsed))
				continue;

			bool bDuplicate = false;
			for (const auto& existing : g_stations)
			{
				if (EqualsIgnoreCase(existing.Name, parsed.Name))
				{
					bDuplicate = true;
					break;
				}
			}

			if (bDuplicate)
			{
				Logger::Printf("[Radio] Ignoring duplicate station name '%s' in config.txt.\n", parsed.Name.c_str());
				continue;
			}

			g_stations.push_back(std::move(parsed));
		}

		g_initialized = true;
		g_restoreMusicRequested.store(false, std::memory_order_release);

		if (g_radioEnabled && !g_stations.empty())
		{
			Logger::Printf("[Radio] Initialized %zu radio station(s) (Volume=%.2f, Cooldown=%ds).\n",
				g_stations.size(), g_radioVolume, g_radioCooldownSeconds);
		}
		else if (!g_radioEnabled)
		{
			Logger::Printf("[Radio] Online radio disabled via config.txt (RadioEnabled=0).\n");
		}
		else
		{
			Logger::Printf("[Radio] Online radio disabled (no valid entries in RadioStations).\n");
		}
	}

	void BeginShutdown()
	{
		if (g_hasSavedOriginalMusicVolume)
		{
			g_restoreMusicRequested.store(true, std::memory_order_release);
		}

		g_currentStreamGen.store(0, std::memory_order_release);
		EnqueueWorkerCommand(WorkerCommand{ EWorkerCmdType::Stop, 0, {}, 0.0f });
	}

	bool NeedsGameMusicRestore()
	{
		return g_restoreMusicRequested.load(std::memory_order_acquire);
	}

	void RestoreGameMusicOnGameThread()
	{
		if (g_hasSavedOriginalMusicVolume)
		{
			SDK::UMOSSettingsLocal* settings = FindMOSSettingsLocal();
			if (settings)
			{
				settings->SetMusicVolume(g_savedOriginalMusicVolume);
				Logger::Printf("[Radio] Restored UE MusicVolume to %.2f\n", g_savedOriginalMusicVolume);
			}
			else
			{
				Logger::Printf("[Radio] Warning: Could not find UMOSSettingsLocal to restore UE MusicVolume.\n");
			}
			g_hasSavedOriginalMusicVolume = false;
		}
		g_lastObservedWorld = nullptr;
		g_restoreMusicRequested.store(false, std::memory_order_release);
	}

	void Shutdown()
	{
		g_pendingSwitch = {};
		g_currentStreamGen.store(0, std::memory_order_release);

		{
			std::lock_guard<std::mutex> lock(g_stateMutex);
			g_radioPlaying = false;
			g_activeStation = {};
			g_activeRequestId = 0;
		}

		std::thread threadToJoin;
		{
			std::lock_guard<std::mutex> lock(g_workerMutex);
			if (g_workerStarted)
			{
				while (!g_workerQueue.empty())
					g_workerQueue.pop();
				g_workerQueue.push(WorkerCommand{ EWorkerCmdType::Exit, 0, {}, 0.0f });
				g_workerStarted = false;
				threadToJoin = std::move(g_workerThread);
			}
		}
		g_workerCv.notify_all();

		if (threadToJoin.joinable())
		{
			threadToJoin.join();
		}

		{
			std::lock_guard<std::mutex> lock(g_eventMutex);
			while (!g_eventQueue.empty())
				g_eventQueue.pop();
		}

		{
			std::lock_guard<std::mutex> lock(g_stateMutex);
			g_initialized = false;
		}
	}

	bool IsRadioFeatureEnabled()
	{
		std::lock_guard<std::mutex> lock(g_stateMutex);
		return g_initialized && g_radioEnabled && !g_stations.empty();
	}

	const std::vector<RadioStation>& GetConfiguredStations()
	{
		return g_stations;
	}

	std::vector<std::string> GetStationActionChoices()
	{
		std::lock_guard<std::mutex> lock(g_stateMutex);
		std::vector<std::string> choices;
		choices.reserve(g_stations.size() + 1);
		for (const auto& station : g_stations)
		{
			choices.push_back(station.Name);
		}
		choices.push_back("game_music");
		return choices;
	}

	bool IsRadioPlaying()
	{
		std::lock_guard<std::mutex> lock(g_stateMutex);
		return g_radioPlaying;
	}

	std::string GetActiveStationName()
	{
		std::lock_guard<std::mutex> lock(g_stateMutex);
		return g_radioPlaying ? g_activeStation.Name : "game_music";
	}

	std::string GetActiveStationUrl()
	{
		std::lock_guard<std::mutex> lock(g_stateMutex);
		return g_radioPlaying ? g_activeStation.Url : std::string{};
	}

	bool IsValidStationChoice(const std::string& stationName, std::string& outCanonicalName)
	{
		std::lock_guard<std::mutex> lock(g_stateMutex);
		if (!g_initialized || !g_radioEnabled || g_stations.empty())
			return false;

		RadioStation resolved{};
		bool bIsGameMusic = false;
		if (!TryResolveStationChoiceLocked(stationName, resolved, bIsGameMusic))
			return false;

		outCanonicalName = bIsGameMusic ? "game_music" : resolved.Name;
		return true;
	}

	void HandleAction(NeuroMarbles& client, MarblesGameState& state, const PendingAction& action)
	{
		bool bSuccess = false;
		std::string resp;

		auto failAndRefund = [&]()
		{
			if (action.HasNeuroResponse)
			{
				ClearRadioCooldown();
				client.sendActionResultById(action.ResponseId, false, resp);
			}
		};

		if (!IsRadioFeatureEnabled())
		{
			resp = "Online radio is disabled or has no configured stations.";
			failAndRefund();
			return;
		}

		const ENeuroState currentState = state.CurrentState.load(std::memory_order_acquire);
		if (currentState == STAGE_Race_Game_Started && !Mode_Race::AreRaceStartedActionsReady())
		{
			resp = "The race is still starting! Wait until the countdown finishes before changing the radio.";
			failAndRefund();
			return;
		}

		if (g_pendingSwitch.bActive)
		{
			resp = "Already switching radio stations, please wait a moment.";
			failAndRefund();
			return;
		}

		std::string requestedStation;
		bool bParsedStation = false;
		if (!action.RawData.empty())
		{
			try
			{
				nlohmann::json parsedData = nlohmann::json::parse(action.RawData);
				if (parsedData.is_string())
				{
					parsedData = nlohmann::json::parse(parsedData.get<std::string>());
				}
				if (parsedData.is_object() && parsedData.contains("station") && parsedData["station"].is_string())
				{
					requestedStation = parsedData["station"].get<std::string>();
					bParsedStation = true;
				}
			}
			catch (const std::exception& e)
			{
				Logger::Printf("[Radio] JSON parse error in set_radio_station: %s\n", e.what());
			}
		}

		if (!bParsedStation || requestedStation.empty())
		{
			resp = "Invalid parameters. Please provide string 'station'.";
			failAndRefund();
			return;
		}

		RadioStation targetStation{};
		bool bIsGameMusic = false;
		std::string validChoices;
		float volume = 0.35f;
		uint64_t requestId = 0;

		{
			std::lock_guard<std::mutex> lock(g_stateMutex);
			if (!TryResolveStationChoiceLocked(requestedStation, targetStation, bIsGameMusic))
			{
				validChoices = FormatChoicesListUnlocked();
				resp = "Unknown station '" + requestedStation + "'. Valid options: " + validChoices + ".";
				failAndRefund();
				return;
			}
			volume = g_radioVolume;
			requestId = g_nextRequestId++;
		}

		if (bIsGameMusic)
		{
			const bool bWasPlaying = IsRadioPlaying();
			g_currentStreamGen.store(0, std::memory_order_release);
			EnqueueWorkerCommand(WorkerCommand{ EWorkerCmdType::Stop, 0, {}, 0.0f });
			SetActiveRadioState(false, {}, 0);
			RestoreGameMusicOnGameThread();

			bSuccess = true;
			resp = bWasPlaying
				? "Stopped the online radio and restored the in-game music."
				: "In-game music is already playing.";
			Logger::Printf("[Radio] Switched audio back to in-game music.\n");

			if (action.HasNeuroResponse)
			{
				client.sendActionResultById(action.ResponseId, bSuccess, resp);
			}
			return;
		}

		// Already streaming this exact station: no need to reconnect
		{
			std::lock_guard<std::mutex> lock(g_stateMutex);
			if (g_radioPlaying && EqualsIgnoreCase(g_activeStation.Name, targetStation.Name))
			{
				MuteGameMusicOnGameThread();
				resp = "Radio station '" + targetStation.Name + "' is already playing!";
				Logger::Printf("[Radio] Station '%s' already active.\n", targetStation.Name.c_str());
				if (action.HasNeuroResponse)
				{
					client.sendActionResultById(action.ResponseId, true, resp);
				}
				return;
			}
		}

		if (!EnsureWorkerStarted())
		{
			resp = "Could not start the radio audio worker.";
			failAndRefund();
			return;
		}

		// Mark pending switch before sending Open to the worker thread
		g_pendingSwitch.bActive = true;
		g_pendingSwitch.RequestId = requestId;
		g_pendingSwitch.TargetStation = targetStation;
		g_pendingSwitch.Action = action;
		g_pendingSwitch.Deadline = std::chrono::steady_clock::now() + std::chrono::seconds(8);

		// Stop any previous playing station while buffering the new one
		SetActiveRadioState(false, {}, 0);
		EnqueueWorkerCommand(WorkerCommand{ EWorkerCmdType::Open, requestId, targetStation.Url, volume });

		Logger::Printf("[Radio] Switching stream to '%s' (%s)...\n",
			targetStation.Name.c_str(), targetStation.Url.c_str());
	}

	void Tick(NeuroMarbles& client, MarblesGameState& state)
	{
		(void)state;

		if (g_restoreMusicRequested.load(std::memory_order_acquire))
		{
			RestoreGameMusicOnGameThread();
		}

		std::queue<EngineEvent> eventsToProcess;
		{
			std::lock_guard<std::mutex> lock(g_eventMutex);
			eventsToProcess.swap(g_eventQueue);
		}

		while (!eventsToProcess.empty())
		{
			const EngineEvent ev = std::move(eventsToProcess.front());
			eventsToProcess.pop();

			if (g_pendingSwitch.bActive && ev.Generation == g_pendingSwitch.RequestId)
			{
				const PendingSwitchState completedSwitch = g_pendingSwitch;
				g_pendingSwitch = {};

				if (ev.Type == EEngineEventType::Playing)
				{
					MuteGameMusicOnGameThread();
					SetActiveRadioState(true, completedSwitch.TargetStation, completedSwitch.RequestId);

					const std::string okMsg = "Switched radio to '" + completedSwitch.TargetStation.Name +
						"'! In-game music is now muted.";
					Logger::Printf("[Radio] Now streaming '%s'.\n", completedSwitch.TargetStation.Name.c_str());

					if (completedSwitch.Action.HasNeuroResponse)
					{
						client.sendActionResultById(completedSwitch.Action.ResponseId, true, okMsg);
					}
				}
				else
				{
					g_currentStreamGen.store(0, std::memory_order_release);
					EnqueueWorkerCommand(WorkerCommand{ EWorkerCmdType::Stop, completedSwitch.RequestId, {}, 0.0f });
					SetActiveRadioState(false, {}, 0);
					RestoreGameMusicOnGameThread();

					const std::string failMsg = "Failed to open radio station '" + completedSwitch.TargetStation.Name +
						"' (" + ev.Message + "). Restored in-game music.";
					Logger::Printf("[Radio] %s\n", failMsg.c_str());

					if (completedSwitch.Action.HasNeuroResponse)
					{
						ClearRadioCooldown();
						client.sendActionResultById(completedSwitch.Action.ResponseId, false, failMsg);
					}
				}
				continue;
			}

			// Unexpected runtime failure/end on the currently playing station
			bool bMatchesActive = false;
			std::string activeName;
			{
				std::lock_guard<std::mutex> lock(g_stateMutex);
				if (g_radioPlaying && ev.Generation == g_activeRequestId)
				{
					bMatchesActive = true;
					activeName = g_activeStation.Name;
					g_radioPlaying = false;
					g_activeStation = {};
					g_activeRequestId = 0;
				}
			}

			if (bMatchesActive && (ev.Type == EEngineEventType::Error || ev.Type == EEngineEventType::Ended))
			{
				g_currentStreamGen.store(0, std::memory_order_release);
				EnqueueWorkerCommand(WorkerCommand{ EWorkerCmdType::Stop, ev.Generation, {}, 0.0f });
				RestoreGameMusicOnGameThread();

				const std::string ctxMsg = "The radio stream '" + activeName + "' stopped (" + ev.Message +
					"). In-game music has been restored.";
				Logger::Printf("[Radio] %s\n", ctxMsg.c_str());
				client.sendContext(ctxMsg, true);
			}
		}

		const auto now = std::chrono::steady_clock::now();
		if (g_pendingSwitch.bActive && now >= g_pendingSwitch.Deadline)
		{
			const PendingSwitchState timedOutSwitch = g_pendingSwitch;
			g_pendingSwitch = {};

			g_currentStreamGen.store(0, std::memory_order_release);
			EnqueueWorkerCommand(WorkerCommand{ EWorkerCmdType::Stop, timedOutSwitch.RequestId, {}, 0.0f });
			SetActiveRadioState(false, {}, 0);
			RestoreGameMusicOnGameThread();

			const std::string timeoutMsg = "Timed out waiting for radio station '" + timedOutSwitch.TargetStation.Name +
				"' to buffer. Restored in-game music.";
			Logger::Printf("[Radio] %s\n", timeoutMsg.c_str());

			if (timedOutSwitch.Action.HasNeuroResponse)
			{
				ClearRadioCooldown();
				client.sendActionResultById(timedOutSwitch.Action.ResponseId, false, timeoutMsg);
			}
		}

		// Ensure UE map/world transitions never unmute in-game music while radio is playing
		if (IsRadioPlaying() && !g_pendingSwitch.bActive)
		{
			SDK::UWorld* currentWorld = SDK::UWorld::GetWorld();
			if (currentWorld != g_lastObservedWorld || now >= g_nextVolumeVerifyTime)
			{
				MuteGameMusicOnGameThread();
			}
		}
	}

	void CancelPendingSwitch(NeuroMarbles& client, const std::string& reason)
	{
		if (g_restoreMusicRequested.load(std::memory_order_acquire))
		{
			RestoreGameMusicOnGameThread();
		}

		if (!g_pendingSwitch.bActive)
			return;

		const PendingSwitchState cancelled = g_pendingSwitch;
		g_pendingSwitch = {};

		g_currentStreamGen.store(0, std::memory_order_release);
		EnqueueWorkerCommand(WorkerCommand{ EWorkerCmdType::Stop, cancelled.RequestId, {}, 0.0f });
		SetActiveRadioState(false, {}, 0);
		RestoreGameMusicOnGameThread();

		if (cancelled.Action.HasNeuroResponse)
		{
			ClearRadioCooldown();
			client.sendActionResultById(cancelled.Action.ResponseId, false, reason);
		}
	}
}
