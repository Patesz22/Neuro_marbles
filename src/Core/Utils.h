#pragma once
#include <cstdint>
#include <string>

void PressKey(char key);

std::string WideToUtf8(const std::wstring& wide);
std::wstring Utf8ToWide(const std::string& utf8);
std::string CleanPlayerNameUtf8(const std::wstring& wide);

namespace SDK
{
    class UObject;
}

namespace MemoryHelpers
{
    bool SafeRead4Bytes(uintptr_t address, int32_t* outInt, float* outFloat);
    bool SafeWriteFloat(uintptr_t address, float value);
    bool SafeCopyMemory(void* destination, void* source, size_t size);
    bool IsValidLiveUObject(const SDK::UObject* Obj);
}

void InspectUIWidgets();
