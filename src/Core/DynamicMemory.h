#pragma once
#include <string>
#include "SDK.hpp"
#include "Core/Utils.h"

// For future updates and for easier mod updates after a game update.
// Doesn't serve much purpose currently
 
namespace MemoryHelpers
{

    // Find any active Object/Widget by its string name
    inline SDK::UObject* FindObjectByName(const std::string& ObjectName, bool bRequireTransient = false)
    {
        if (!SDK::UObject::GObjects)
            return nullptr;

        const int initialCount = SDK::UObject::GObjects->Num();
        for (int i = initialCount - 1; i >= 0; --i)
        {
            if (i >= SDK::UObject::GObjects->Num())
                break;

            SDK::UObject* Obj = SDK::UObject::GObjects->GetByIndex(i);
            if (!IsValidLiveUObject(Obj))
                continue;

            std::string fullName = Obj->GetFullName();

            if (fullName.find(ObjectName) != std::string::npos)
            {
                // If it's a UI widget, we usually only want it if it's currently on screen (Transient)
                if (bRequireTransient && fullName.find("Transient") == std::string::npos) 
                    continue;

                return Obj;
            }
        }
        return nullptr;
    }

    // Find any Blueprint Function in memory by its string name
    inline SDK::UFunction* FindFunctionByName(const std::string& FunctionName)
    {
        if (!SDK::UObject::GObjects)
            return nullptr;

        SDK::UClass* functionClass = SDK::UFunction::StaticClass();
        if (!functionClass)
            return nullptr;

        // Functions are loaded early, so we sweep forward!
        const int numObjects = SDK::UObject::GObjects->Num();
        for (int i = 0; i < numObjects; ++i)
        {
            if (i >= SDK::UObject::GObjects->Num())
                break;

            SDK::UObject* Obj = SDK::UObject::GObjects->GetByIndex(i);
            if (!IsValidLiveUObject(Obj))
                continue;

            if (!Obj->IsA(functionClass))
                continue;

            std::string fullName = Obj->GetFullName();
            if (fullName.find(FunctionName) != std::string::npos)
            {
                return static_cast<SDK::UFunction*>(Obj);
            }
        }
        return nullptr;
    }
}

