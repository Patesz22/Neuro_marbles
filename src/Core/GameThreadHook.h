#pragma once
#include <functional>

namespace SDK
{
    class UObject;
    class UFunction;
}

namespace GameThreadHook
{
    using TickCallbackFn = std::function<void()>;

    void SetTickCallback(TickCallbackFn callback);

    // Optional high-frequency (render-frame-synced) GameThread callback used only while custom camera smoothing is active
    void SetFastCameraTickCallback(TickCallbackFn callback);
    void SetFastCameraTickActive(bool bActive);

    // Subclasses UnrealWindow with a 10ms WM_TIMER so ticks execute reliably on the UE GameThread
    void EnsureHooksInstalled();

    // Invokes UObject::ProcessEvent safely
    void CallOriginalProcessEvent(const SDK::UObject* pThis, SDK::UFunction* Function, void* Parms);

    // Stops the GameThread timer, restores UnrealWindow WndProc, and drains in-flight calls before DLL unload
    void UninstallAllHooks();

    // Returns true if called from the recorded UE GameThread
    bool IsOnGameThread();

    // Monotonic timestamp (ms) of the last GameThread tick callback
    long long GetLastTickMs();
}
