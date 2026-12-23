#include "core/engine.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <map>
#include <mutex>
#include <unordered_map>
#include <thread>
#include <vector>
#include <windows.h>

#include "tadm.h"
#include "xt/core/log.h"
#include "xt/core/scan.h"

namespace tadm::engine
{
    namespace
    {
        ue::FChunkedFixedUObjectArray* objects = nullptr;
        ue::FNamePool* names = nullptr;
        ue::UObject** world = nullptr;
        ProcessEventFn processEvent = nullptr;
        std::atomic<bool> ready = false;

        std::string Narrow(const wchar_t* text, int length)
        {
            const int size = WideCharToMultiByte(CP_UTF8, 0, text, length, nullptr, 0, nullptr, nullptr);
            std::string result(size, '\0');
            WideCharToMultiByte(CP_UTF8, 0, text, length, result.data(), size, nullptr, nullptr);
            return result;
        }

        ue::FUObjectItem* ItemAt(int32_t index)
        {
            if (!objects || index < 0 || index >= objects->NumElements)
                return nullptr;
            const auto chunk = index / ue::FChunkedFixedUObjectArray::ElementsPerChunk;
            if (chunk >= objects->NumChunks || !objects->Objects[chunk])
                return nullptr;
            return &objects->Objects[chunk][index % ue::FChunkedFixedUObjectArray::ElementsPerChunk];
        }

        // An object still loading on the loader thread can have a half-written class pointer, so it's skipped
        // like the engine's own object iterators skip it on the game thread.
        bool Live(const ue::FUObjectItem* item)
        {
            return item && item->Object &&
                   !(item->Flags & (ue::off::PendingKill | ue::off::Unreachable | ue::off::AsyncLoading));
        }

        std::mutex swapLock;
        std::vector<std::pair<ue::UFunction*, NativeFn>> swaps;

        void* volatile* ThunkOf(ue::UFunction* function)
        {
            return reinterpret_cast<void* volatile*>(reinterpret_cast<uint8_t*>(function) + ue::off::FunctionFunc);
        }

        // Lookups run on the game thread, but the start thread makes a few before the hooks are in.
        std::mutex lookupLock;
        std::map<std::string, Weak, std::less<>> classes;
        std::map<std::string, ULONGLONG, std::less<>> misses;
        std::map<std::pair<const void*, std::string>, ue::UFunction*> functions;

        // Only the last path segment, so FindObject can skip most objects without building full names.
        std::string_view LastSegment(std::string_view fullName)
        {
            const auto cut = fullName.find_last_of(". :");
            return cut == std::string_view::npos ? fullName : fullName.substr(cut + 1);
        }
    }

    bool Init(std::stop_token stop)
    {
        if (const auto at = scan::Global("GObjects", "48 8B 05 ?? ?? ?? ?? 48 8B 0C C8 48 8D 04 D1", 3, 7))
            objects = reinterpret_cast<ue::FChunkedFixedUObjectArray*>(*at);
        if (const auto at = scan::Global("GNames", "48 8D 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? C6 05 ?? ?? ?? ?? 01 0F 10 03", 3, 7))
            names = reinterpret_cast<ue::FNamePool*>(*at);
        if (const auto at = scan::Global("GWorld", "48 8B 1D ?? ?? ?? ?? 48 85 DB 74 ?? 41 B0 01", 3, 7))
            world = reinterpret_cast<ue::UObject**>(*at);

        if (!objects || !names)
        {
            log::Error("engine not usable without GObjects and GNames");
            return false;
        }

        using namespace std::chrono;
        const auto deadline = steady_clock::now() + 60s;
        while (objects->NumElements < 1000 || !names->Blocks[0])
        {
            if (stop.stop_requested())
                return false;
            if (steady_clock::now() > deadline)
            {
                log::Error("engine never filled its object array, {} objects", objects->NumElements);
                return false;
            }
            std::this_thread::sleep_for(100ms);
        }

        for (int32_t i = 0; i < ObjectCount() && !processEvent; ++i)
            if (const auto object = ObjectAt(i))
            {
                const auto address = reinterpret_cast<uintptr_t>(ue::VTableOf(object)[ue::off::ProcessEventIndex]);
                if (scan::InText(address))
                    processEvent = reinterpret_cast<ProcessEventFn>(address);
                else
                    break;
            }
        if (processEvent)
            log::Info("ProcessEvent at +{:#x}", reinterpret_cast<uintptr_t>(processEvent) - scan::ImageBase());
        else
            log::Error("ProcessEvent not found in the vtable");

        ready = true;
        log::Info("engine ready, {} objects", objects->NumElements);
        return true;
    }

    bool Ready()
    {
        return ready;
    }

    std::string Name(ue::FName name)
    {
        if (!names)
            return {};

        const auto block = static_cast<uint32_t>(name.ComparisonIndex) >> 16;
        const auto offset = (static_cast<uint32_t>(name.ComparisonIndex) & 0xFFFF) * ue::FNamePool::Stride;
        if (block > names->CurrentBlock || block >= ue::FNamePool::MaxBlocks || !names->Blocks[block])
            return {};

        // A stale object can carry any index, so keep every read inside the written part of the block.
        const uint32_t used = block == names->CurrentBlock ? names->CurrentByteCursor : ue::FNamePool::BlockSize;
        if (offset + 2 > used)
            return {};

        const uint8_t* entry = names->Blocks[block] + offset;
        uint16_t header;
        std::memcpy(&header, entry, sizeof(header));
        const bool wide = header & 1;
        const int length = header >> 6;
        if (offset + 2 + static_cast<uint32_t>(length) * (wide ? 2 : 1) > used)
            return {};

        std::string text = wide ? Narrow(reinterpret_cast<const wchar_t*>(entry + 2), length)
                                : std::string(reinterpret_cast<const char*>(entry + 2), length);
        if (name.Number > 0)
            text += "_" + std::to_string(name.Number - 1);
        return text;
    }

    bool NameEquals(ue::FName name, std::string_view text)
    {
        if (!names || name.Number != 0)
            return Name(name) == text;

        const auto block = static_cast<uint32_t>(name.ComparisonIndex) >> 16;
        const auto offset = (static_cast<uint32_t>(name.ComparisonIndex) & 0xFFFF) * ue::FNamePool::Stride;
        if (block > names->CurrentBlock || block >= ue::FNamePool::MaxBlocks || !names->Blocks[block])
            return false;
        const uint32_t used = block == names->CurrentBlock ? names->CurrentByteCursor : ue::FNamePool::BlockSize;
        if (offset + 2 > used)
            return false;

        const uint8_t* entry = names->Blocks[block] + offset;
        uint16_t header;
        std::memcpy(&header, entry, sizeof(header));
        if (header & 1)
            return Name(name) == text;
        const size_t length = header >> 6;
        return length == text.size() && offset + 2 + length <= used && std::memcmp(entry + 2, text.data(), length) == 0;
    }

    bool NameMatches(ue::FName name, std::string_view text)
    {
        if (NameEquals(name, text))
            return true;
        std::string spelled = Name(name);
        if (spelled.size() != text.size())
            return false;
        // The engine ignores case in names and shows whichever casing it saw first, which isn't always the one in
        // the Blueprint.
        for (size_t i = 0; i < spelled.size(); ++i)
        {
            const auto c = static_cast<unsigned char>(spelled[i]);
            const char plain = std::isalnum(c) || c == '_' ? spelled[i] : '_';
            if (std::tolower(static_cast<unsigned char>(plain)) != std::tolower(static_cast<unsigned char>(text[i])))
                return false;
        }
        return true;
    }

    bool ClassIs(const ue::UObject* object, std::string_view name)
    {
        return object && NameEquals(ue::NameOf(reinterpret_cast<const ue::UObject*>(ue::ClassOf(object))), name);
    }

    bool IsA(const ue::UObject* object, const ue::UObject* type)
    {
        for (auto walk = reinterpret_cast<const ue::UStruct*>(ue::ClassOf(object)); walk; walk = ue::SuperOf(walk))
            if (reinterpret_cast<const ue::UObject*>(walk) == type)
                return true;
        return false;
    }

    bool IsTemplate(const ue::UObject* object)
    {
        return ue::Read<int32_t>(object, ue::off::ObjectFlags) & (ue::off::ClassDefaultObjectFlag | ue::off::ArchetypeObjectFlag);
    }

    ue::UObject* Weak::Get() const
    {
        if (!object)
            return nullptr;
        const auto item = ItemAt(index);
        return item && item->Object == object && Live(item) ? object : nullptr;
    }

    Weak MakeWeak(ue::UObject* object)
    {
        return object ? Weak{object, ue::Read<int32_t>(object, ue::off::ObjectIndex)} : Weak{};
    }

    ue::UObject* FindClass(std::string_view name)
    {
        std::scoped_lock guard(lookupLock);
        if (const auto it = classes.find(name); it != classes.end())
            if (const auto found = it->second.Get())
                return found;
        // Each miss walks every object, so a class that isn't loaded yet is looked for again a second later at most.
        const ULONGLONG now = GetTickCount64();
        if (const auto it = misses.find(name); it != misses.end() && now - it->second < 1000)
            return nullptr;
        misses.insert_or_assign(std::string(name), now);

        // Every class is an object whose own class derives from UClass. Following ClassOf up from
        // anything ends at UClass itself, the one class that is its own class.
        const ue::UObject* classClass = nullptr;
        for (int32_t i = 0; i < ObjectCount() && !classClass; ++i)
            if (auto at = ObjectAt(i))
            {
                for (int depth = 0; at && depth < 8; ++depth)
                {
                    const auto next = reinterpret_cast<ue::UObject*>(ue::ClassOf(at));
                    if (next == at)
                    {
                        classClass = at;
                        break;
                    }
                    at = next;
                }
            }
        if (!classClass)
            return nullptr;

        std::unordered_map<const void*, bool> isMeta;
        const auto meta = [&](const ue::UObject* type) {
            const auto [it, added] = isMeta.try_emplace(type, false);
            if (added)
                for (auto walk = reinterpret_cast<const ue::UStruct*>(type); walk; walk = ue::SuperOf(walk))
                    if (reinterpret_cast<const ue::UObject*>(walk) == classClass)
                    {
                        it->second = true;
                        break;
                    }
            return it->second;
        };

        for (int32_t i = 0; i < ObjectCount(); ++i)
        {
            const auto object = ObjectAt(i);
            if (!object || !NameEquals(ue::NameOf(object), name))
                continue;
            if (!meta(reinterpret_cast<const ue::UObject*>(ue::ClassOf(object))))
                continue;
            classes[std::string(name)] = MakeWeak(object);
            return object;
        }
        return nullptr;
    }

    void SwapNative(ue::UFunction* function, NativeFn replacement, NativeFn& original)
    {
        auto* slot = ThunkOf(function);
        original = reinterpret_cast<NativeFn>(*slot);
        std::scoped_lock guard(swapLock);
        swaps.emplace_back(function, original);
        InterlockedExchangePointer(slot, reinterpret_cast<void*>(replacement));
    }

    void RestoreNative(ue::UFunction* function)
    {
        std::scoped_lock guard(swapLock);
        const auto it = std::ranges::find(swaps, function, &std::pair<ue::UFunction*, NativeFn>::first);
        if (it == swaps.end())
            return;
        InterlockedExchangePointer(ThunkOf(function), reinterpret_cast<void*>(it->second));
        swaps.erase(it);
    }

    void RestoreNatives()
    {
        std::scoped_lock guard(swapLock);
        for (const auto& [function, original] : swaps)
        {
            InterlockedExchangePointer(ThunkOf(function), reinterpret_cast<void*>(original));
            log::Warn("put back the native thunk of {}", Name(reinterpret_cast<const ue::UObject*>(function)));
        }
        swaps.clear();
    }

    ue::UObject* FindInstance(std::string_view className)
    {
        const auto type = FindClass(className);
        if (!type)
            return nullptr;
        for (int32_t i = 0; i < ObjectCount(); ++i)
        {
            const auto item = ItemAt(i);
            if (!Live(item))
                continue;
            const auto object = item->Object;
            if (reinterpret_cast<ue::UObject*>(ue::ClassOf(object)) != type)
                continue;
            if (ue::Read<int32_t>(object, ue::off::ObjectFlags) & ue::off::ClassDefaultObjectFlag)
                continue;
            return object;
        }
        return nullptr;
    }

    ue::UFunction* FindFunction(const ue::UObject* object, std::string_view name)
    {
        if (!object)
            return nullptr;
        const auto type = ue::ClassOf(object);
        std::scoped_lock guard(lookupLock);
        const auto key = std::make_pair(static_cast<const void*>(type), std::string(name));
        if (const auto it = functions.find(key); it != functions.end())
            return it->second;

        ue::UFunction* found = nullptr;
        for (auto walk = reinterpret_cast<const ue::UStruct*>(type); walk && !found; walk = ue::SuperOf(walk))
            for (auto field = ue::Read<ue::UField*>(walk, ue::off::StructChildren); field;
                 field = ue::Read<ue::UField*>(field, ue::off::FieldNext))
                if (NameMatches(ue::NameOf(reinterpret_cast<const ue::UObject*>(field)), name))
                {
                    found = reinterpret_cast<ue::UFunction*>(field);
                    break;
                }
        functions[key] = found;
        return found;
    }

    std::string Name(const ue::UObject* object)
    {
        return object ? Name(ue::NameOf(object)) : std::string{};
    }

    std::string FullName(const ue::UObject* object)
    {
        if (!object)
            return {};

        std::vector<const ue::UObject*> chain;
        for (auto at = object; at; at = ue::OuterOf(at))
            chain.push_back(at);

        const auto isPackage = [](const ue::UObject* at) {
            return at && Name(reinterpret_cast<const ue::UObject*>(ue::ClassOf(at))) == "Package";
        };

        // Same rule as UE's GetPathName. A colon marks an object whose outer isn't a package but sits
        // straight under one, like Map.Map:PersistentLevel.
        std::string path;
        for (auto it = chain.rbegin(); it != chain.rend(); ++it)
        {
            if (!path.empty())
            {
                const auto outer = *(it - 1);
                path += !isPackage(outer) && isPackage(ue::OuterOf(outer)) ? ':' : '.';
            }
            path += Name(*it);
        }
        return Name(reinterpret_cast<const ue::UObject*>(ue::ClassOf(object))) + " " + path;
    }

    int32_t ObjectCount()
    {
        return objects ? objects->NumElements : 0;
    }

    ue::UObject* ObjectAt(int32_t index)
    {
        const auto item = ItemAt(index);
        return Live(item) ? item->Object : nullptr;
    }

    ue::UObject* FindObject(std::string_view fullName)
    {
        const auto last = LastSegment(fullName);
        for (int32_t i = 0; i < ObjectCount(); ++i)
        {
            const auto object = ObjectAt(i);
            if (object && NameEquals(ue::NameOf(object), last) && FullName(object) == fullName)
                return object;
        }
        return nullptr;
    }

    ue::UObject* World()
    {
        return world ? *world : nullptr;
    }

    ProcessEventFn ProcessEventAddress()
    {
        return processEvent;
    }
}
