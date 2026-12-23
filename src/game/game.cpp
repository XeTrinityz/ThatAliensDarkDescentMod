#include "game/game.h"

#include <algorithm>
#include <atomic>
#include <format>
#include <map>
#include <string>
#include <unordered_set>
#include <vector>
#include <windows.h>

#include "xt/unreal/engine.h"
#include "xt/unreal/gamethread.h"
#include "tadm.h"
#include "xt/core/log.h"

namespace tadm::game
{
    namespace
    {
        std::atomic<bool> inMission = false;
        std::atomic<bool> onOtago = false;

        // Game thread. A broken name would otherwise log on every tick that runs into it.
        void WarnOnce(std::string text)
        {
            static std::unordered_set<std::string> said;
            if (said.insert(text).second)
                log::Warn("{}", text);
        }

        void NoFunction(const ue::UObject* object, std::string_view function)
        {
            WarnOnce(std::format("{} has no function {}",
                object ? engine::Name(reinterpret_cast<const ue::UObject*>(ue::ClassOf(object))) : "null", function));
        }

        ue::UObject* Follow(ue::UObject* object, std::string_view className, std::string_view property)
        {
            return object ? Read<ue::UObject*>(object, className, property).value_or(nullptr) : nullptr;
        }
    }

    ue::UObject* GameMode()
    {
        return Follow(engine::World(), "World", "AuthorityGameMode");
    }

    ue::UObject* State()
    {
        return Follow(engine::World(), "World", "GameState");
    }

    ue::UObject* Instance()
    {
        return Follow(engine::World(), "World", "OwningGameInstance");
    }

    ue::UObject* Controller()
    {
        const auto instance = Instance();
        const auto players = instance ? Read<ue::TArray<ue::UObject*>>(instance, "GameInstance", "LocalPlayers") : std::nullopt;
        if (!players || !players->Data || players->Num < 1)
            return nullptr;
        return Follow(players->Data[0], "LocalPlayer", "PlayerController");
    }

    ue::UObject* Pawn()
    {
        return Follow(Controller(), "Controller", "Pawn");
    }

    std::vector<TableRow> TableRows(const ue::UObject* table)
    {
        struct Element
        {
            ue::FName key;
            const uint8_t* data;
            int32_t hashNext;
            int32_t hashIndex;
        };
        static_assert(sizeof(Element) == 0x18);
        // UDataTable's rows aren't a property. They follow its RowStruct.
        const auto rowStruct = reflect::Offset("DataTable", "RowStruct");
        std::vector<TableRow> rows;
        if (table && rowStruct)
            for (const auto& element : ue::LiveElements<Element>(table, static_cast<size_t>(*rowStruct) + 8))
                rows.push_back({engine::Name(element.key), element.key, element.data});
        return rows;
    }

    std::optional<int32_t> Column(const ue::UObject* table, std::string_view name)
    {
        const auto type = Read<ue::UObject*>(table, "DataTable", "RowStruct").value_or(nullptr);
        return type ? reflect::FieldOffset(type, name) : std::nullopt;
    }

    std::optional<bool> Flag(const ue::UObject* object, std::string_view property)
    {
        for (auto type = object ? reinterpret_cast<const ue::UStruct*>(ue::ClassOf(object)) : nullptr; type; type = ue::SuperOf(type))
            for (auto field = ue::ChildPropertiesOf(type); field; field = ue::NextOf(field))
                if (engine::NameEquals(ue::NameOf(field), property))
                {
                    const auto byte = static_cast<size_t>(ue::OffsetOf(reinterpret_cast<const ue::FProperty*>(field))) +
                                      ue::Read<uint8_t>(field, xt::unreal::off::BoolPropertyByteOffset);
                    return (ue::Read<uint8_t>(object, byte) & ue::Read<uint8_t>(field, xt::unreal::off::BoolPropertyFieldMask)) != 0;
                }
        return std::nullopt;
    }

    std::optional<ue::FVector> Where(ue::UObject* actor)
    {
        return actor ? Return<ue::FVector>(actor, "K2_GetActorLocation") : std::nullopt;
    }

    void Refresh()
    {
        const auto state = State();
        const auto is = [state](std::string_view className) {
            const auto type = state ? engine::FindClass(className) : nullptr;
            return type && engine::IsA(state, type);
        };
        onOtago = is("ASFGameState_BaseManagement");
        inMission = !onOtago && is("ASFGameState_TacticalMode") && Read<bool>(Squad(), "Squad", "bIsInit").value_or(false);
    }

    bool HasSave()
    {
        return inMission || onOtago;
    }

    bool InMission()
    {
        return inMission;
    }

    bool OnOtago()
    {
        return onOtago;
    }

    ue::UObject* Part(const ue::UObject* object, std::string_view property)
    {
        for (auto type = object ? reinterpret_cast<const ue::UStruct*>(ue::ClassOf(object)) : nullptr; type; type = ue::SuperOf(type))
            if (const auto offset = reflect::FieldOffset(type, property))
                return ue::Read<ue::UObject*>(object, static_cast<size_t>(*offset));
        return nullptr;
    }

    ue::UObject* Actor(std::string_view className)
    {
        struct Found
        {
            engine::Weak actor;
            ULONGLONG asked = 0;
        };
        static std::map<std::string, Found, std::less<>> known;
        auto it = known.find(className);
        if (it == known.end())
            it = known.emplace(std::string(className), Found{}).first;
        auto& found = it->second;
        if (const auto actor = found.actor.Get())
            return actor;
        const ULONGLONG now = GetTickCount64();
        const auto type = engine::FindClass(className);
        const auto state = State();
        if (now - found.asked < 500 || !type || !state)
            return nullptr;
        found.asked = now;
        const auto actor = Return<ue::UObject*>(Defaults("GameplayStatics"), "GetActorOfClass", [&](Params& params) {
            return params.Set<ue::UObject*>("WorldContextObject", state) && params.Set<ue::UObject*>("ActorClass", type);
        }).value_or(nullptr);
        if (actor)
            found.actor = engine::MakeWeak(actor);
        return actor;
    }

    std::vector<ue::UObject*> Actors(std::string_view className)
    {
        // The engine fills the array it's handed and keeps that array's memory, so each class gets its own back every
        // time and nothing piles up.
        static std::map<std::string, ue::TArray<ue::UObject*>, std::less<>> arrays;
        const auto type = engine::FindClass(className);
        const auto state = State();
        if (!type || !state)
            return {};
        auto& array = arrays[std::string(className)];
        Call(
            Defaults("GameplayStatics"), "GetAllActorsOfClass",
            [&](Params& params) {
                return params.Set<ue::UObject*>("WorldContextObject", state) && params.Set<ue::UObject*>("ActorClass", type) &&
                    params.Set("OutActors", array);
            },
            [&array](Params& params) { array = params.Get<ue::TArray<ue::UObject*>>("OutActors").value_or(array); });
        return array.Data && array.Num > 0 ? std::vector<ue::UObject*>(array.Data, array.Data + array.Num) : std::vector<ue::UObject*>{};
    }

    ue::UObject* Squad()
    {
        return Actor("PlayerSquad");
    }

    ue::UObject* Inventory()
    {
        return Part(Squad(), "Inventory");
    }

    ue::UObject* Events()
    {
        return Read<ue::UObject*>(InMission() ? GameMode() : nullptr, "ASFGameModeBase_TacticalMode", "EventSystem").value_or(nullptr);
    }

    ue::UObject* Hive()
    {
        const auto events = Events();
        return events ? Return<ue::UObject*>(events, "GetAlienSystemic").value_or(nullptr) : nullptr;
    }

    std::vector<ue::UObject*> Marines()
    {
        std::vector<ue::UObject*> marines;
        if (InMission())
            marines = List<ue::UObject*>(Squad(), "Squad", "SquadMembers");
        else if (OnOtago())
        {
            struct Element
            {
                int32_t id;
                ue::UObject* marine;
                int32_t hashNext;
                int32_t hashIndex;
            };
            static_assert(sizeof(Element) == 0x18);
            if (const auto offset = reflect::Offset("ASFGameState_BaseManagement", "Marines"))
                for (const auto& element : ue::LiveElements<Element>(State(), static_cast<size_t>(*offset)))
                    marines.push_back(element.marine);
        }
        std::erase(marines, nullptr);
        return marines;
    }

    std::vector<ue::UObject*> Enemies()
    {
        static std::vector<engine::Weak> found;
        static ULONGLONG searched = 0;
        constexpr uint8_t Dead = 15;
        if (const ULONGLONG now = GetTickCount64(); now - searched >= 500)
        {
            searched = now;
            found.clear();
            for (const auto alien : InMission() ? Actors("Alien") : std::vector<ue::UObject*>{})
                if (Return<uint8_t>(alien, "GetAiState").value_or(Dead) != Dead)
                    found.push_back(engine::MakeWeak(alien));
            const auto friends = List<ue::UObject*>(Squad(), "Squad", "Allies");
            for (const auto human : InMission() ? Actors("HumanoidMarine") : std::vector<ue::UObject*>{})
            {
                const auto squad = Read<ue::UObject*>(human, "HumanoidTactical", "Squad").value_or(nullptr);
                if (squad && !Read<bool>(squad, "Squad", "bPlayerSquad").value_or(true) &&
                    std::ranges::find(friends, human) == friends.end() && !Return<bool>(human, "IsDead").value_or(true))
                    found.push_back(engine::MakeWeak(human));
            }
        }
        std::vector<ue::UObject*> live;
        for (const auto& weak : found)
            if (const auto enemy = weak.Get())
                live.push_back(enemy);
        return live;
    }

    ue::UObject* Room(std::string_view className)
    {
        return OnOtago() ? Actor(className) : nullptr;
    }

    std::optional<ue::FName> Tag(std::string_view text)
    {
        static std::map<std::string, ue::FName, std::less<>> known;
        if (const auto it = known.find(text); it != known.end())
            return it->second;
        const auto name = MakeName(std::wstring(text.begin(), text.end()));
        if (name)
            known.emplace(text, *name);
        return name;
    }

    std::vector<ue::UObject*> Assets(std::string_view className)
    {
        struct Found
        {
            std::vector<engine::Weak> objects;
            ULONGLONG searched = 0;
        };
        static std::map<std::string, Found, std::less<>> known;
        auto it = known.find(className);
        if (it == known.end())
            it = known.emplace(std::string(className), Found{}).first;
        auto& found = it->second;

        std::vector<ue::UObject*> live;
        for (const auto& weak : found.objects)
            if (const auto object = weak.Get())
                live.push_back(object);
        const ULONGLONG now = GetTickCount64();
        if (now - found.searched < (live.empty() ? 1000u : 10000u))
            return live;
        found.searched = now;

        const auto type = engine::FindClass(className);
        live.clear();
        found.objects.clear();
        for (int32_t i = 0, count = engine::ObjectCount(); type && i < count; ++i)
        {
            const auto object = engine::ObjectAt(i);
            if (!object || engine::IsTemplate(object) || !engine::IsA(object, type))
                continue;
            live.push_back(object);
            found.objects.push_back(engine::MakeWeak(object));
        }
        return live;
    }

    ue::UObject* Defaults(std::string_view className)
    {
        const auto type = engine::FindClass(className);
        return type ? ue::Read<ue::UObject*>(type, xt::unreal::off::ClassDefaultObject) : nullptr;
    }

    ue::UObject* Spawn(ue::UObject* context, std::string_view className, const ue::FTransform& transform)
    {
        const auto defaults = Defaults("GameplayStatics");
        const auto type = engine::FindClass(className);
        if (!defaults || !type)
            return nullptr;
        constexpr uint8_t AlwaysSpawn = 1;
        const auto actor = Return<ue::UObject*>(defaults, "BeginDeferredActorSpawnFromClass", [&](Params& params) {
            return params.Set<ue::UObject*>("WorldContextObject", context) && params.Set<ue::UObject*>("ActorClass", type) &&
                   params.Set("SpawnTransform", transform) && params.Set("CollisionHandlingOverride", AlwaysSpawn);
        }).value_or(nullptr);
        if (!actor)
            return nullptr;
        Call(defaults, "FinishSpawningActor", [&](Params& params) {
            return params.Set<ue::UObject*>("Actor", actor) && params.Set("SpawnTransform", transform);
        });
        return actor;
    }

    std::optional<ue::FName> MakeName(std::wstring_view text)
    {
        const auto library = Defaults("KismetStringLibrary");
        if (!library)
            return std::nullopt;
        const std::wstring terminated(text);
        const auto size = static_cast<int32_t>(terminated.size() + 1);
        const ue::FString string{terminated.c_str(), size, size};
        return Return<ue::FName>(library, "Conv_StringToName", [&string](Params& params) { return params.Set("inString", string); });
    }

    std::optional<ue::FText> MakeText(std::wstring_view text)
    {
        const auto library = Defaults("KismetTextLibrary");
        if (!library)
            return std::nullopt;
        const std::wstring terminated(text);
        const auto size = static_cast<int32_t>(terminated.size() + 1);
        const ue::FString string{terminated.c_str(), size, size};
        return Return<ue::FText>(library, "Conv_StringToText", [&string](Params& params) { return params.Set("inString", string); });
    }

    std::string TextString(const ue::FText& text)
    {
        const auto library = Defaults("KismetTextLibrary");
        const auto string = library ? Return<ue::FString>(library, "Conv_TextToString",
                                          [&text](Params& params) { return params.Set("InText", text); })
                                    : std::nullopt;
        return string ? Utf8(*string) : std::string{};
    }

    std::string Utf8(const ue::FString& text)
    {
        int length = 0;
        while (text.Data && length < text.Num && text.Data[length])
            ++length;
        const int size = WideCharToMultiByte(CP_UTF8, 0, text.Data, length, nullptr, 0, nullptr, nullptr);
        std::string out(static_cast<size_t>(std::max(size, 0)), '\0');
        if (size > 0)
            WideCharToMultiByte(CP_UTF8, 0, text.Data, length, out.data(), size, nullptr, nullptr);
        return out;
    }

    std::vector<ue::UObject*> ComponentsOf(ue::UObject* actor, std::string_view className)
    {
        const auto type = engine::FindClass(className);
        std::vector<ue::UObject*> components;
        Call(
            actor, "K2_GetComponentsByClass", [type](Params& params) { return type && params.Set<ue::UObject*>("ComponentClass", type); },
            [&components](Params& params) { components = params.Array<ue::UObject*>("ReturnValue"); });
        return components;
    }

    Params::Params(ue::UFunction* target)
        // The game reads the parameters buffer even for functions that take none.
        : function(target), buffer(static_cast<size_t>(std::max(ue::Read<int32_t>(target, xt::unreal::off::StructSize), 1)))
    {
    }

    void* Params::Data()
    {
        return buffer.data();
    }

    bool Params::Missing(std::string_view name) const
    {
        WarnOnce(std::format("{} has no parameter {}", engine::Name(reinterpret_cast<const ue::UObject*>(function)), name));
        return false;
    }

    bool Call(ue::UObject* object, std::string_view function, const std::function<bool(Params&)>& fill,
        const std::function<void(Params&)>& after)
    {
        const auto target = engine::FindFunction(object, function);
        if (!target)
        {
            NoFunction(object, function);
            return false;
        }
        Params params(target);
        if (fill && !fill(params))
            return false;
        gamethread::ProcessEvent(object, target, params.Data());
        if (after)
            after(params);
        return true;
    }

    bool Call(ue::UObject* object, std::string_view function)
    {
        return Call(object, function, {}, {});
    }
}
