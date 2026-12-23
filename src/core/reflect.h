#pragma once

#include <cstdint>
#include <initializer_list>
#include <optional>
#include <string_view>
#include <vector>

#include "core/ue.h"
#include "tadm.h"

namespace tadm::reflect
{
    // Byte offset of a property on a class, found by name through the game's own type data.
    // Walks up the parent classes. Hits and missing properties are cached. A class that isn't loaded
    // yet is looked up again next time.
    std::optional<int32_t> Offset(std::string_view className, std::string_view propertyName);

    // The same for a function's parameters or any struct already in hand. Not cached.
    std::optional<int32_t> FieldOffset(const void* type, std::string_view propertyName);

    // One number in the game's memory, with the type it's kept as.
    struct Number
    {
        enum class Kind
        {
            Float,
            Double,
            Int,
        };
        uint8_t* at = nullptr;
        Kind kind = Kind::Float;

        double Get() const;
        void Set(double value) const;
    };

    // Every number a property holds: itself, or each value of a map or an array, or any of them inside a struct, like a value per
    // difficulty. Empty when the object has no such property.
    std::vector<Number> Numbers(ue::UObject* object, std::string_view propertyName);

    // Offset of a field inside a struct field, like "Component.Item.Quantity", from the class's start. Not cached.
    std::optional<int32_t> NestedOffset(std::string_view className, std::initializer_list<std::string_view> path);
}
