#include "Core/GameThreadHook.h"
#include "Core/Common.h"

#include <atomic>
#include <chrono>
#include <cstring>
#include <mutex>
#include <thread>

#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif

namespace GameThreadHook
{
    namespace
    {
        constexpr UINT_PTR kTickTimerId = 0x4E4D5449u; // 'NMTI'
        constexpr UINT kTickIntervalMs = 10u;
        constexpr UINT kFastFrameMsg = WM_APP + 0x054Du; // Coalesced per-frame camera tick message

        std::mutex g_HookMutex;
        HWND g_HookedHwnd = nullptr;
        std::atomic<HWND> g_HookedHwndAtomic{ nullptr };
        std::atomic<WNDPROC> g_OriginalWndProc{ nullptr };
        std::atomic<bool> g_ShuttingDown{ false };
        std::atomic<int> g_ActiveHookCalls{ 0 };
        std::atomic<DWORD> g_GameThreadId{ 0 };
        std::atomic<long long> g_LastTickMs{ 0 };

        std::atomic<bool> g_FastCameraTickActive{ false };
        std::atomic<bool> g_FastMsgPending{ false };
        std::atomic<long long> g_LastFastTickUs{ 0 };
        std::thread g_FastPacerThread;

        std::mutex g_CallbackMutex;
        TickCallbackFn g_TickCallback;
        TickCallbackFn g_FastCameraTickCallback;

        long long SteadyNowMs()
        {
            return std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now().time_since_epoch()).count();
        }

        long long SteadyNowUs()
        {
            return std::chrono::duration_cast<std::chrono::microseconds>(
                std::chrono::steady_clock::now().time_since_epoch()).count();
        }

        void FastPacerThreadMain()
        {
            HANDLE hTimer = CreateWaitableTimerExW(
                nullptr,
                nullptr,
                CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                TIMER_ALL_ACCESS);

            while (!g_ShuttingDown.load(std::memory_order_acquire))
            {
                if (!g_FastCameraTickActive.load(std::memory_order_acquire))
                {
                    Sleep(15);
                    continue;
                }

                HWND hwnd = g_HookedHwndAtomic.load(std::memory_order_acquire);
                if (hwnd && !g_FastMsgPending.exchange(true, std::memory_order_acq_rel))
                {
                    if (!PostMessageW(hwnd, kFastFrameMsg, 0, 0))
                    {
                        g_FastMsgPending.store(false, std::memory_order_release);
                    }
                }

                if (hTimer)
                {
                    LARGE_INTEGER dueTime{};
                    dueTime.QuadPart = -20000LL; // 2.0ms relative wait (syncs 1:1 with up to 240+ FPS frames)
                    if (SetWaitableTimer(hTimer, &dueTime, 0, nullptr, nullptr, FALSE))
                    {
                        WaitForSingleObject(hTimer, 5);
                    }
                    else
                    {
                        Sleep(2);
                    }
                }
                else
                {
                    Sleep(2);
                }
            }

            if (hTimer)
            {
                CloseHandle(hTimer);
            }
        }

        void EnsureFastPacerStartedLocked()
        {
            if (!g_FastPacerThread.joinable() && !g_ShuttingDown.load(std::memory_order_acquire))
            {
                g_FastPacerThread = std::thread(FastPacerThreadMain);
            }
        }

        struct ScopedCallCounter
        {
            ScopedCallCounter()
            {
                g_ActiveHookCalls.fetch_add(1, std::memory_order_acq_rel);
            }
            ~ScopedCallCounter()
            {
                g_ActiveHookCalls.fetch_sub(1, std::memory_order_acq_rel);
            }
        };

        struct WindowSearchContext
        {
            DWORD TargetPid = 0;
            HWND VisibleMatch = nullptr;
            HWND AnyMatch = nullptr;
        };

        BOOL CALLBACK EnumGameWindowsProc(HWND hwnd, LPARAM lParam)
        {
            auto* ctx = reinterpret_cast<WindowSearchContext*>(lParam);
            DWORD windowPid = 0;
            GetWindowThreadProcessId(hwnd, &windowPid);
            if (windowPid != ctx->TargetPid)
                return TRUE;

            wchar_t className[64] = {};
            if (GetClassNameW(hwnd, className, static_cast<int>(sizeof(className) / sizeof(className[0]))) <= 0)
                return TRUE;

            if (wcscmp(className, L"UnrealWindow") != 0)
                return TRUE;

            if (!ctx->AnyMatch)
                ctx->AnyMatch = hwnd;

            if (IsWindowVisible(hwnd))
            {
                ctx->VisibleMatch = hwnd;
                return FALSE;
            }

            return TRUE;
        }

        HWND FindGameWindow()
        {
            WindowSearchContext ctx{};
            ctx.TargetPid = GetCurrentProcessId();
            EnumWindows(&EnumGameWindowsProc, reinterpret_cast<LPARAM>(&ctx));
            return ctx.VisibleMatch ? ctx.VisibleMatch : ctx.AnyMatch;
        }

        void DispatchGameThreadTick()
        {
            const DWORD currentTid = GetCurrentThreadId();
            DWORD expectedTid = 0;
            g_GameThreadId.compare_exchange_strong(expectedTid, currentTid, std::memory_order_acq_rel);

            if (currentTid != g_GameThreadId.load(std::memory_order_acquire))
                return;

            thread_local bool bInsideTick = false;
            if (bInsideTick)
                return;

            bInsideTick = true;
            g_LastTickMs.store(SteadyNowMs(), std::memory_order_release);

            TickCallbackFn cb;
            {
                std::lock_guard<std::mutex> lock(g_CallbackMutex);
                cb = g_TickCallback;
            }

            if (cb)
            {
                cb();
            }

            bInsideTick = false;
        }

        void DispatchFastCameraTick()
        {
            const DWORD currentTid = GetCurrentThreadId();
            const DWORD gameTid = g_GameThreadId.load(std::memory_order_acquire);
            if (gameTid != 0 && currentTid != gameTid)
                return;

            thread_local bool bInsideFastTick = false;
            if (bInsideFastTick)
                return;

            // Prevent firing twice within the same Unreal PumpMessages pass (supports up to ~500 FPS)
            const long long nowUs = SteadyNowUs();
            const long long prevUs = g_LastFastTickUs.load(std::memory_order_acquire);
            if (prevUs != 0 && (nowUs - prevUs) < 2000)
                return;
            g_LastFastTickUs.store(nowUs, std::memory_order_release);

            bInsideFastTick = true;

            TickCallbackFn cb;
            {
                std::lock_guard<std::mutex> lock(g_CallbackMutex);
                cb = g_FastCameraTickCallback;
            }

            if (cb)
            {
                cb();
            }

            bInsideFastTick = false;
        }

        LRESULT CALLBACK Hooked_WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
        {
            ScopedCallCounter callGuard;

            WNDPROC origProc = g_OriginalWndProc.load(std::memory_order_acquire);

            if (msg == kFastFrameMsg)
            {
                g_FastMsgPending.store(false, std::memory_order_release);
                if (!g_ShuttingDown.load(std::memory_order_acquire) &&
                    g_FastCameraTickActive.load(std::memory_order_acquire))
                {
                    DispatchFastCameraTick();
                }
                return 0;
            }

            if (msg == WM_TIMER && wParam == kTickTimerId)
            {
                if (g_ShuttingDown.load(std::memory_order_acquire))
                {
                    KillTimer(hwnd, kTickTimerId);
                }
                else
                {
                    DispatchGameThreadTick();
                }
                return 0;
            }

            if (msg == WM_NCDESTROY)
            {
                std::lock_guard<std::mutex> lock(g_HookMutex);
                if (g_HookedHwnd == hwnd)
                {
                    KillTimer(hwnd, kTickTimerId);
                    if (origProc && GetWindowLongPtrW(hwnd, GWLP_WNDPROC) == reinterpret_cast<LONG_PTR>(&Hooked_WndProc))
                    {
                        SetWindowLongPtrW(hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(origProc));
                    }
                    g_HookedHwnd = nullptr;
                    g_HookedHwndAtomic.store(nullptr, std::memory_order_release);
                    g_OriginalWndProc.store(nullptr, std::memory_order_release);
                }
            }

            return origProc
                ? CallWindowProcW(origProc, hwnd, msg, wParam, lParam)
                : DefWindowProcW(hwnd, msg, wParam, lParam);
        }
    }

    void SetTickCallback(TickCallbackFn callback)
    {
        std::lock_guard<std::mutex> lock(g_CallbackMutex);
        g_TickCallback = std::move(callback);
    }

    void SetFastCameraTickCallback(TickCallbackFn callback)
    {
        std::lock_guard<std::mutex> lock(g_CallbackMutex);
        g_FastCameraTickCallback = std::move(callback);
    }

    void SetFastCameraTickActive(bool bActive)
    {
        g_FastCameraTickActive.store(bActive, std::memory_order_release);
        if (!bActive)
        {
            g_FastMsgPending.store(false, std::memory_order_release);
        }
    }

    void EnsureHooksInstalled()
    {
        if (g_ShuttingDown.load(std::memory_order_acquire))
            return;

        std::lock_guard<std::mutex> lock(g_HookMutex);
        if (g_ShuttingDown.load(std::memory_order_acquire))
            return;

        if (g_HookedHwnd != nullptr)
        {
            if (IsWindow(g_HookedHwnd))
            {
                const long long lastTick = g_LastTickMs.load(std::memory_order_acquire);
                if (lastTick == 0 || (SteadyNowMs() - lastTick) > 1000)
                {
                    SetTimer(g_HookedHwnd, kTickTimerId, kTickIntervalMs, nullptr);
                }
                return;
            }

            g_HookedHwnd = nullptr;
            g_HookedHwndAtomic.store(nullptr, std::memory_order_release);
            g_OriginalWndProc.store(nullptr, std::memory_order_release);
        }

        HWND hwnd = FindGameWindow();
        if (!hwnd || !IsWindow(hwnd))
            return;

        const DWORD windowTid = GetWindowThreadProcessId(hwnd, nullptr);
        if (windowTid == 0)
            return;

        WNDPROC currentProc = reinterpret_cast<WNDPROC>(GetWindowLongPtrW(hwnd, GWLP_WNDPROC));
        if (!currentProc)
            return;

        if (currentProc == &Hooked_WndProc)
        {
            g_HookedHwnd = hwnd;
            g_HookedHwndAtomic.store(hwnd, std::memory_order_release);
            g_FastMsgPending.store(false, std::memory_order_release);
            g_GameThreadId.store(windowTid, std::memory_order_release);
            EnsureFastPacerStartedLocked();
            SetTimer(hwnd, kTickTimerId, kTickIntervalMs, nullptr);
            return;
        }

        // Publish original WndProc before swapping GWLP_WNDPROC so Hooked_WndProc never observes null
        g_GameThreadId.store(windowTid, std::memory_order_release);
        g_OriginalWndProc.store(currentProc, std::memory_order_release);

        SetLastError(0);
        const LONG_PTR prev = SetWindowLongPtrW(hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&Hooked_WndProc));
        if (prev == 0 && GetLastError() != 0)
        {
            Logger::Printf("[GameThreadHook] Failed to subclass UnrealWindow (0x%p), err=%lu\n",
                static_cast<void*>(hwnd), GetLastError());
            g_OriginalWndProc.store(nullptr, std::memory_order_release);
            return;
        }

        if (prev != 0 && reinterpret_cast<WNDPROC>(prev) != &Hooked_WndProc)
        {
            g_OriginalWndProc.store(reinterpret_cast<WNDPROC>(prev), std::memory_order_release);
        }

        g_HookedHwnd = hwnd;
        g_HookedHwndAtomic.store(hwnd, std::memory_order_release);
        g_FastMsgPending.store(false, std::memory_order_release);
        EnsureFastPacerStartedLocked();

        if (SetTimer(hwnd, kTickTimerId, kTickIntervalMs, nullptr) == 0)
        {
            Logger::Printf("[GameThreadHook] Warning: SetTimer failed on UnrealWindow (0x%p), err=%lu\n",
                static_cast<void*>(hwnd), GetLastError());
        }
        else
        {
            Logger::Printf("[GameThreadHook] Subclassed UnrealWindow (0x%p, GameThread TID=%lu) with %ums timer.\n",
                static_cast<void*>(hwnd), windowTid, kTickIntervalMs);
        }
    }

    void CallOriginalProcessEvent(const SDK::UObject* pThis, SDK::UFunction* Function, void* Parms)
    {
        if (!pThis || !Function)
            return;

        const_cast<SDK::UObject*>(pThis)->ProcessEvent(Function, Parms);
    }

    void UninstallAllHooks()
    {
        g_ShuttingDown.store(true, std::memory_order_release);
        g_FastCameraTickActive.store(false, std::memory_order_release);
        g_FastMsgPending.store(false, std::memory_order_release);

        {
            std::lock_guard<std::mutex> lock(g_CallbackMutex);
            g_TickCallback = nullptr;
            g_FastCameraTickCallback = nullptr;
        }

        std::thread pacerToJoin;
        {
            std::lock_guard<std::mutex> lock(g_HookMutex);
            if (g_HookedHwnd && IsWindow(g_HookedHwnd))
            {
                KillTimer(g_HookedHwnd, kTickTimerId);

                WNDPROC origProc = g_OriginalWndProc.load(std::memory_order_acquire);
                if (origProc && GetWindowLongPtrW(g_HookedHwnd, GWLP_WNDPROC) == reinterpret_cast<LONG_PTR>(&Hooked_WndProc))
                {
                    SetWindowLongPtrW(g_HookedHwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(origProc));
                }
            }
            g_HookedHwnd = nullptr;
            g_HookedHwndAtomic.store(nullptr, std::memory_order_release);
            g_OriginalWndProc.store(nullptr, std::memory_order_release);
            pacerToJoin = std::move(g_FastPacerThread);
        }

        if (pacerToJoin.joinable())
        {
            pacerToJoin.join();
        }

        // Wait for any in-flight Hooked_WndProc calls to exit cleanly before DLL unload
        auto waitStart = std::chrono::steady_clock::now();
        while (g_ActiveHookCalls.load(std::memory_order_acquire) > 0)
        {
            if (std::chrono::steady_clock::now() - waitStart > std::chrono::milliseconds(2000))
                break;
            Sleep(1);
        }
        Sleep(50);
    }

    bool IsOnGameThread()
    {
        DWORD gameTid = g_GameThreadId.load(std::memory_order_acquire);
        return gameTid != 0 && GetCurrentThreadId() == gameTid;
    }

    long long GetLastTickMs()
    {
        return g_LastTickMs.load(std::memory_order_acquire);
    }
}
