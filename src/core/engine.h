#pragma once

#include <cstdint>
#include <stop_token>
#include <string>
#include <string_view>

#include "core/ue.h"
#include "tadm.h"

namespace tadm::engine
{
    // Scans for the engine globals and waits up to 60 s for the object array to fill.
    bool Init(std::stop_token stop);
    bool Ready();

    std::string Name(ue::FName name);
    std::string Name(const ue::UObject* object);

    // "Class /Script/Engine.World" form: class name, a space, then the path the way UE writes it.
    std::string FullName(const ue::UObject* object);

    int32_t ObjectCount();
    // Null for an empty slot and for an object that's dying or still loading.
    ue::UObject* ObjectAt(int32_t index);
    ue::UObject* FindObject(std::string_view fullName);

    // Null when the GWorld scan missed or no world is loaded.
    ue::UObject* World();

    // Compares without building a string. Exact case, like the dump shows the names.
    bool NameEquals(ue::FName name, std::string_view text);

    // Also takes the dump's spelling, where anything but letters, digits and _ became _, and any case. Builds a
    // string when the exact compare fails, so keep it off hot paths.
    bool NameMatches(ue::FName name, std::string_view text);

    // Whether the object's own class has this short name. Builds no string.
    bool ClassIs(const ue::UObject* object, std::string_view name);
    // Whether the object's class is `type` or derives from it.
    bool IsA(const ue::UObject* object, const ue::UObject* type);
    // Class defaults and the templates a Blueprint keeps its parts in. They hold values but are never in the world.
    bool IsTemplate(const ue::UObject* object);

    // A pointer plus the slot it lives in, so a gone object is noticed without reading its memory.
    struct Weak
    {
        ue::UObject* object = nullptr;
        int32_t index = -1;

        // Null once the object is gone or marked for destruction.
        ue::UObject* Get() const;
    };
    Weak MakeWeak(ue::UObject* object);

    // A class, native or Blueprint, by its short name like "BP_CarManager_C". Cached once found.
    ue::UObject* FindClass(std::string_view name);
    // The first live object of exactly that class that isn't its class default object.
    ue::UObject* FindInstance(std::string_view className);
    // Searches the object's class and its parents. Cached per class.
    ue::UFunction* FindFunction(const ue::UObject* object, std::string_view name);

    // A native function's thunk, the code every call jumps to, Blueprint calls included. Swapping it catches
    // calls that never go through ProcessEvent. `original` gets the old thunk before the swap goes live, so a call
    // already on its way in can use it. Game thread.
    using NativeFn = void (*)(ue::UObject* context, void* stack, void* result);
    void SwapNative(ue::UFunction* function, NativeFn replacement, NativeFn& original);
    // Puts back the thunk SwapNative replaced.
    void RestoreNative(ue::UFunction* function);
    // Every swap still in place, for unload, so no game function points into this module after it. Any thread.
    void RestoreNatives();

    using ProcessEventFn = void (*)(ue::UObject*, ue::UFunction*, void*);
    ProcessEventFn ProcessEventAddress();
}
