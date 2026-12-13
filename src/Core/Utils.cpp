#include "Core/Utils.h"
#include "Core/GameState.h"
#include "Core/Common.h"
#include <windows.h>

namespace MemoryHelpers
{
    bool SafeRead4Bytes(uintptr_t address, int32_t* outInt, float* outFloat)
    {
        if (!address || !outInt || !outFloat)
            return false;

        __try
        {
            *outInt = *reinterpret_cast<int32_t*>(address);
            *outFloat = *reinterpret_cast<float*>(address);
            return true;
        }
        __except (EXCEPTION_EXECUTE_HANDLER)
        {
            return false;
        }
    }

    bool SafeWriteFloat(uintptr_t address, float value)
    {
        if (!address)
            return false;

        __try
        {
            *reinterpret_cast<float*>(address) = value;
            return true;
        }
        __except (EXCEPTION_EXECUTE_HANDLER)
        {
            return false;
        }
    }

    bool SafeCopyMemory(void* destination, void* source, size_t size)
    {
        if (!source || !destination || size <= 0) return false;

        __try
        {
            memcpy(destination, source, size);
            return true;
        }
        __except (EXCEPTION_EXECUTE_HANDLER)
        {
            return false;
        }
    }
    bool IsValidLiveUObject(const SDK::UObject* Obj)
    {
        int32_t d = 0;
        float df = 0.0f;
        if (!Obj || !SafeRead4Bytes(reinterpret_cast<uintptr_t>(Obj), &d, &df))
            return false;

        const uint32_t flags = static_cast<uint32_t>(Obj->Flags);
        constexpr uint32_t kInvalidFlags =
            static_cast<uint32_t>(SDK::EObjectFlags::ClassDefaultObject) |
            static_cast<uint32_t>(SDK::EObjectFlags::BeginDestroyed) |
            static_cast<uint32_t>(SDK::EObjectFlags::FinishDestroyed) |
            static_cast<uint32_t>(SDK::EObjectFlags::MirroredGarbage);

        if ((flags & kInvalidFlags) != 0)
            return false;

        if (!Obj->Class || !SafeRead4Bytes(reinterpret_cast<uintptr_t>(Obj->Class), &d, &df))
            return false;

        return true;
    }
};

std::string WideToUtf8(const std::wstring& wide)
{
    if (wide.empty())
        return {};

    const int sizeNeeded = WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), nullptr, 0, nullptr, nullptr);
    if (sizeNeeded <= 0)
        return {};

    std::string result(static_cast<size_t>(sizeNeeded), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), result.data(), sizeNeeded, nullptr, nullptr);
    return result;
}

std::wstring Utf8ToWide(const std::string& utf8)
{
    if (utf8.empty())
        return {};

    const int sizeNeeded = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    if (sizeNeeded <= 0)
        return {};

    std::wstring result(static_cast<size_t>(sizeNeeded), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), result.data(), sizeNeeded);
    return result;
}

std::string CleanPlayerNameUtf8(const std::wstring& wide)
{
    std::string utf8 = WideToUtf8(wide);
    std::string cleaned;
    cleaned.reserve(utf8.size());

    for (unsigned char c : utf8)
    {
        if (c >= 0x20 && c != 0x7F)
        {
            cleaned.push_back(static_cast<char>(c));
        }
    }

    return cleaned;
}

void PressKey(char key)
{
    HWND gameWindow = FindWindowA("UnrealWindow", "Marbles On Stream");
    if (!gameWindow)
    {
        gameWindow = FindWindowA("UnrealWindow", NULL); // Fallback
    }

    if (gameWindow)
    {
        UINT scanCode = MapVirtualKeyA(key, MAPVK_VK_TO_VSC);

        // Construct the exact 32-bit lParam that Unreal Engine requires
        LPARAM lParamDown = 1 | (scanCode << 16);
        LPARAM lParamUp = 1 | (scanCode << 16) | (1 << 30) | (1 << 31);

        // Send the formatted messages
        PostMessage(gameWindow, WM_KEYDOWN, (WPARAM)key, lParamDown);
        Sleep(50); // Important: Give UE's tick rate time to process the Down state
        PostMessage(gameWindow, WM_KEYUP, (WPARAM)key, lParamUp);

        Logger::Printf("[Action]: Sent UE-Formatted Background Key: %c\n", key);
    }
    else
    {
        Logger::Printf("[ERROR] Could not find the UnrealWindow!\n");
    }
}

void InspectUIWidgets()
{
    if (!SDK::UObject::GObjects)
        return;

    SDK::UClass* userWidgetClass = SDK::UUserWidget::StaticClass();
    if (!userWidgetClass)
        return;

    const int numObjects = SDK::UObject::GObjects->Num();
    for (int i = 0; i < numObjects; ++i)
    {
        if (i >= SDK::UObject::GObjects->Num())
            break;

        SDK::UObject* Obj = SDK::UObject::GObjects->GetByIndex(i);
        if (!MemoryHelpers::IsValidLiveUObject(Obj))
            continue;

        if (Obj->IsA(userWidgetClass))
        {
            SDK::UUserWidget* Widget = static_cast<SDK::UUserWidget*>(Obj);

            if (Widget->IsVisible() && Widget->IsHovered())
            {
                Logger::Printf("\n[UI WIDGET CLICKED]\n");
                Logger::Printf("Instance: %s\n", Widget->GetName().c_str());
                Logger::Printf("Class:    %s\n", Widget->GetFullName().c_str());
            }
        }
    }
}
