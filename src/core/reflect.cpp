#include "core/reflect.h"

#include <cmath>
#include <cstring>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>

#include "core/engine.h"
#include "tadm.h"
#include "xt/core/log.h"

namespace tadm::reflect
{
    namespace
    {
        std::mutex lock;
        std::unordered_map<std::string, std::optional<int32_t>> cache;
        std::unordered_set<std::string> missingClasses;

        const ue::UStruct* FindClass(std::string_view name)
        {
            return reinterpret_cast<const ue::UStruct*>(engine::FindClass(name));
        }

        bool KindIs(const ue::FProperty* property, std::string_view name)
        {
            const auto kind = ue::Read<const uint8_t*>(property, ue::off::FFieldClass);
            return kind && engine::NameEquals(ue::Read<ue::FName>(kind, 0), name);
        }

        void Collect(const ue::FProperty* property, uint8_t* at, std::vector<Number>& out)
        {
            if (KindIs(property, "FloatProperty"))
                out.push_back({at, Number::Kind::Float});
            else if (KindIs(property, "DoubleProperty"))
                out.push_back({at, Number::Kind::Double});
            else if (KindIs(property, "IntProperty"))
                out.push_back({at, Number::Kind::Int});
            else if (KindIs(property, "StructProperty"))
            {
                for (auto type = ue::Read<const ue::UStruct*>(property, ue::off::StructPropertyStruct); type; type = ue::SuperOf(type))
                    for (auto field = ue::ChildPropertiesOf(type); field; field = ue::NextOf(field))
                    {
                        const auto inner = reinterpret_cast<const ue::FProperty*>(field);
                        Collect(inner, at + ue::OffsetOf(inner), out);
                    }
            }
            else if (KindIs(property, "ArrayProperty"))
            {
                const auto inner = ue::Read<const ue::FProperty*>(property, ue::off::ArrayPropertyInner);
                const auto size = ue::Read<int32_t>(inner, ue::off::PropertyElementSize);
                const auto data = ue::Read<ue::TArray<uint8_t>>(at, 0);
                for (int32_t i = 0; data.Data && i < data.Num; ++i)
                    Collect(inner, data.Data + static_cast<size_t>(i) * size, out);
            }
            else if (KindIs(property, "MapProperty"))
            {
                const auto value = ue::Read<const ue::FProperty*>(property, ue::off::MapPropertyValue);
                const auto valueAt = ue::Read<int32_t>(property, ue::off::MapPropertyValueOffset);
                const auto size = ue::Read<int32_t>(property, ue::off::MapPropertyElementSize);
                const auto data = ue::Read<ue::TArray<uint8_t>>(at, 0);
                const auto heap = ue::Read<const uint32_t*>(at, ue::off::SetAllocationHeap);
                const auto bits = heap ? heap : reinterpret_cast<const uint32_t*>(at + ue::off::SetAllocationInline);
                for (int32_t i = 0; data.Data && i < data.Num; ++i)
                    if (bits[i / 32] >> (i % 32) & 1)
                        Collect(value, data.Data + static_cast<size_t>(i) * size + valueAt, out);
            }
        }
    }

    double Number::Get() const
    {
        switch (kind)
        {
        case Kind::Double:
            return ue::Read<double>(at, 0);
        case Kind::Int:
            return ue::Read<int32_t>(at, 0);
        default:
            return ue::Read<float>(at, 0);
        }
    }

    void Number::Set(double value) const
    {
        if (kind == Kind::Double)
            std::memcpy(at, &value, sizeof(value));
        else if (kind == Kind::Int)
        {
            const auto whole = static_cast<int32_t>(std::lround(value));
            std::memcpy(at, &whole, sizeof(whole));
        }
        else
        {
            const auto single = static_cast<float>(value);
            std::memcpy(at, &single, sizeof(single));
        }
    }

    std::vector<Number> Numbers(ue::UObject* object, std::string_view propertyName)
    {
        std::vector<Number> out;
        if (!object)
            return out;
        for (auto type = reinterpret_cast<const ue::UStruct*>(ue::ClassOf(object)); type; type = ue::SuperOf(type))
            for (auto field = ue::ChildPropertiesOf(type); field; field = ue::NextOf(field))
                if (engine::NameEquals(ue::NameOf(field), propertyName))
                {
                    const auto property = reinterpret_cast<const ue::FProperty*>(field);
                    Collect(property, reinterpret_cast<uint8_t*>(object) + ue::OffsetOf(property), out);
                    return out;
                }
        return out;
    }

    std::optional<int32_t> FieldOffset(const void* type, std::string_view propertyName)
    {
        for (auto walk = static_cast<const ue::UStruct*>(type); walk; walk = ue::SuperOf(walk))
            for (auto field = ue::ChildPropertiesOf(walk); field; field = ue::NextOf(field))
                if (engine::NameMatches(ue::NameOf(field), propertyName))
                    return ue::OffsetOf(reinterpret_cast<const ue::FProperty*>(field));
        return std::nullopt;
    }

    std::optional<int32_t> NestedOffset(std::string_view className, std::initializer_list<std::string_view> path)
    {
        const ue::UStruct* type = FindClass(className);
        int32_t total = 0;
        size_t left = path.size();
        for (const auto name : path)
        {
            const ue::FField* found = nullptr;
            for (auto walk = type; walk && !found; walk = ue::SuperOf(walk))
                for (auto field = ue::ChildPropertiesOf(walk); field; field = ue::NextOf(field))
                    if (engine::NameEquals(ue::NameOf(field), name))
                    {
                        found = field;
                        break;
                    }
            if (!found)
                return std::nullopt;
            total += ue::OffsetOf(reinterpret_cast<const ue::FProperty*>(found));
            // Every name but the last is a struct property, which has an inner type.
            if (--left)
                type = ue::Read<const ue::UStruct*>(found, ue::off::StructPropertyStruct);
        }
        return total;
    }

    std::optional<int32_t> Offset(std::string_view className, std::string_view propertyName)
    {
        std::string key = std::string(className) + "." + std::string(propertyName);
        std::scoped_lock guard(lock);
        if (const auto it = cache.find(key); it != cache.end())
            return it->second;

        // A Blueprint class may only load later, like in the garage, so a missing class isn't cached.
        const auto found = FindClass(className);
        if (!found)
        {
            if (missingClasses.emplace(className).second)
                log::Warn("class {} not loaded", className);
            return std::nullopt;
        }

        std::optional<int32_t> result;
        for (auto type = found; type && !result; type = ue::SuperOf(type))
            for (auto field = ue::ChildPropertiesOf(type); field; field = ue::NextOf(field))
                if (engine::NameEquals(ue::NameOf(field), propertyName))
                {
                    result = ue::OffsetOf(reinterpret_cast<const ue::FProperty*>(field));
                    break;
                }

        if (!result)
            log::Warn("property {} not found", key);
        cache.emplace(std::move(key), result);
        return result;
    }
}
