#include "features/track.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <vector>

#include "xt/unreal/engine.h"
#include "tadm.h"
#include "xt/core/log.h"
#include "xt/features/feature.h"

namespace tadm::track
{
    namespace
    {
        using Bytes = std::array<uint8_t, 16>;

        // One of our writes and the game's value it stood in for.
        struct Wrote
        {
            Bytes value{};
            Bytes original{};
        };

        struct Field
        {
            engine::Weak object;
            int32_t offset;
            size_t size;
            Bytes original{};
            // Our last few writes, newest last.
            std::vector<Wrote> writes;
            std::vector<const Feature*> features;

            uint8_t* At() const
            {
                return reinterpret_cast<uint8_t*>(object.object) + offset;
            }

            bool Holds(const Bytes& value) const
            {
                return std::memcmp(At(), value.data(), size) == 0;
            }
        };

        // A slider being dragged writes a new value each step, so only the last few are worth matching.
        constexpr size_t KeptWrites = 4;

        std::vector<Field> fields;

        Field* FindField(const ue::UObject* object, int32_t offset)
        {
            for (auto& field : fields)
                if (field.object.object == object && field.offset == offset)
                    return &field;
            return nullptr;
        }

        // A field that doesn't hold our last write was written by the game, and that value is the one to put back.
        // When it holds one of our older writes, the game saved our value and put it back later, so the original
        // that write stood in for still counts. Without that, a multiplied value would grow on every round trip.
        void Sync(Field& field)
        {
            if (field.writes.empty() || field.Holds(field.writes.back().value))
                return;
            for (const auto& wrote : field.writes)
                if (field.Holds(wrote.value))
                {
                    field.original = wrote.original;
                    return;
                }
            std::memcpy(field.original.data(), field.At(), field.size);
        }

        Field* Take(const Feature* feature, ue::UObject* object, int32_t offset, size_t size)
        {
            if (!object || size > sizeof(Bytes))
                return nullptr;
            auto field = FindField(object, offset);
            if (!field)
            {
                field = &fields.emplace_back(Field{engine::MakeWeak(object), offset, size});
                std::memcpy(field->original.data(), field->At(), size);
            }
            if (field->size != size)
                return nullptr;
            if (std::ranges::find(field->features, feature) == field->features.end())
                field->features.push_back(feature);
            Sync(*field);
            return field;
        }
    }

    bool Original(const Feature* feature, ue::UObject* object, int32_t offset, void* out, size_t size)
    {
        const auto field = Take(feature, object, offset, size);
        if (!field)
            return false;
        std::memcpy(out, field->original.data(), size);
        return true;
    }

    void Write(const Feature* feature, ue::UObject* object, int32_t offset, const void* value, size_t size)
    {
        const auto field = Take(feature, object, offset, size);
        if (!field)
            return;
        std::memcpy(field->At(), value, size);

        Wrote wrote{{}, field->original};
        std::memcpy(wrote.value.data(), value, size);
        std::erase_if(field->writes, [&wrote](const Wrote& old) { return old.value == wrote.value; });
        field->writes.push_back(wrote);
        if (field->writes.size() > KeptWrites)
            field->writes.erase(field->writes.begin());
    }

    void Restore(const Feature* feature)
    {
        int restored = 0;
        for (auto& field : fields)
        {
            if (!std::erase(field.features, feature) || !field.features.empty() || !field.object.Get())
                continue;
            Sync(field);
            std::memcpy(field.At(), field.original.data(), field.size);
            ++restored;
        }
        std::erase_if(fields, [](const Field& field) { return field.features.empty(); });
        if (restored)
            log::Info("{} put back {} value(s)", feature->Id(), restored);
    }

    void Prune()
    {
        std::erase_if(fields, [](const Field& field) { return !field.object.Get(); });
    }
}
