#pragma once

#include <cstdint>
#include <cstring>
#include <functional>
#include <vector>
#include <optional>
#include <string>
#include <string_view>

#include "xt/unreal/reflect.h"
#include "xt/unreal/ue.h"
#include "tadm.h"

// The game's own objects. Everything here except HasSave, InMission and OnOtago runs on the game thread.
namespace tadm::game
{
    void Refresh();

    ue::UObject* GameMode();
    ue::UObject* State();
    ue::UObject* Instance();
    ue::UObject* Controller();
    ue::UObject* Pawn();

    // The rows of a data table.
    struct TableRow
    {
        std::string name;
        ue::FName key;
        const uint8_t* data;
    };
    std::vector<TableRow> TableRows(const ue::UObject* table);
    // Where a column is in each of a table's rows.
    std::optional<int32_t> Column(const ue::UObject* table, std::string_view name);

    std::optional<ue::FVector> Where(ue::UObject* actor);

    // The first actor of a class in this world, like the event system. Remembered until it's gone.
    ue::UObject* Actor(std::string_view className);
    // Every actor of a class in this world.
    std::vector<ue::UObject*> Actors(std::string_view className);

    // The player's squad on a mission, and what it carries.
    ue::UObject* Squad();
    ue::UObject* Inventory();
    // Runs the mission: spawns, phases and how angry the hive is.
    ue::UObject* Events();
    ue::UObject* Hive();
    // The squad on a mission, every marine on the Otago.
    std::vector<ue::UObject*> Marines();
    // Every living xeno and hostile human. Looked for twice a second.
    std::vector<ue::UObject*> Enemies();
    // A room of the Otago, like "Medbay".
    ue::UObject* Room(std::string_view className);

    // One of the engine's flags that share a byte, like an actor's bHidden.
    std::optional<bool> Flag(const ue::UObject* object, std::string_view property);

    // For row locks on the render thread. A save is loaded when either of the last two is true.
    bool HasSave();
    bool InMission();
    bool OnOtago();

    // An object pointer the object's own class or a parent keeps, Blueprint ones included.
    ue::UObject* Part(const ue::UObject* object, std::string_view property);

    // Every loaded object of a class, like the config assets the game reads its numbers from. Looked for again every ten
    // seconds, since some only load later.
    std::vector<ue::UObject*> Assets(std::string_view className);

    // Calls a function with no parameters, like the game's debug actions. Takes the real name, which can have
    // spaces where the dump shows underscores. False when it doesn't exist.
    bool Call(ue::UObject* object, std::string_view function);

    // A function's parameters, set by name. Starts zeroed.
    class Params
    {
    public:
        explicit Params(ue::UFunction* function);

        template <class T>
        bool Set(std::string_view name, T value)
        {
            const auto offset = reflect::FieldOffset(function, name);
            if (!offset || *offset + sizeof(T) > buffer.size())
                return Missing(name);
            std::memcpy(buffer.data() + *offset, &value, sizeof(T));
            return true;
        }

        template <class T>
        std::optional<T> Get(std::string_view name)
        {
            const auto offset = reflect::FieldOffset(function, name);
            if (!offset || *offset + sizeof(T) > buffer.size())
            {
                Missing(name);
                return std::nullopt;
            }
            T value;
            std::memcpy(&value, buffer.data() + *offset, sizeof(T));
            return value;
        }

        // Copies an array the function filled in. The engine allocated it with its own allocator, which we
        // can't reach, so the array's few bytes are left behind on purpose.
        template <class T>
        std::vector<T> Array(std::string_view name)
        {
            const auto array = Get<ue::TArray<T>>(name);
            if (!array || !array->Data || array->Num <= 0)
                return {};
            return std::vector<T>(array->Data, array->Data + array->Num);
        }

        void* Data();

    private:
        bool Missing(std::string_view name) const;
        ue::UFunction* function;
        std::vector<uint8_t> buffer;
    };

    // For functions that take parameters. `fill` sets them and returns false to cancel the call. `after`
    // reads what the function wrote back.
    bool Call(ue::UObject* object, std::string_view function, const std::function<bool(Params&)>& fill,
        const std::function<void(Params&)>& after = {});

    // Calls a function and reads the one value it hands back. Empty when the function or the value is missing.
    template <class T>
    std::optional<T> Return(ue::UObject* object, std::string_view function, const std::function<bool(Params&)>& fill = {},
        std::string_view out = "ReturnValue")
    {
        std::optional<T> value;
        Call(object, function, fill, [&value, out](Params& params) { value = params.Get<T>(out); });
        return value;
    }

    // An actor of a class found by its short name, like "CameraActor". `context` is any object in the world to spawn
    // it in. It always spawns, so nothing in the way can stop it. Null when the engine is missing something.
    ue::UObject* Spawn(ue::UObject* context, std::string_view className, const ue::FTransform& transform);

    // The class default object, which static functions like GameplayStatics' are called on.
    ue::UObject* Defaults(std::string_view className);

    // An FName the engine finds or adds, through the game's own string library.
    std::optional<ue::FName> MakeName(std::wstring_view text);
    // The same for the game's tags and other fixed names. Each is only made once.
    std::optional<ue::FName> Tag(std::string_view text);

    // An FText the engine makes, through the game's own text library.
    std::optional<ue::FText> MakeText(std::wstring_view text);

    // An FText as UTF-8, through the game's own text library. Every call leaves the engine's string behind, since its
    // buffer came from the engine's allocator, so cache what's read often.
    std::string TextString(const ue::FText& text);
    std::string Utf8(const ue::FString& text);

    // The actor's components of one class, by its short name.
    std::vector<ue::UObject*> ComponentsOf(ue::UObject* actor, std::string_view className);

    template <class T>
    std::optional<T> Read(const ue::UObject* object, std::string_view className, std::string_view property)
    {
        const auto offset = reflect::Offset(className, property);
        if (!object || !offset)
            return std::nullopt;
        return ue::Read<T>(object, static_cast<size_t>(*offset));
    }

    // An array property's elements, copied.
    template <class T>
    std::vector<T> List(const ue::UObject* object, std::string_view className, std::string_view property)
    {
        const auto array = Read<ue::TArray<T>>(object, className, property);
        return array && array->Data && array->Num > 0 ? std::vector<T>(array->Data, array->Data + array->Num) : std::vector<T>{};
    }
}
