#include "game/tuning.h"

#include <utility>

#include "xt/unreal/reflect.h"
#include "game/game.h"
#include "xt/core/log.h"

namespace tadm::tuning
{
    namespace
    {
        bool Matches(const Source& source, ue::UObject* object)
        {
            if (source.inside.empty())
                return true;
            for (auto outer = ue::OuterOf(object); outer; outer = ue::OuterOf(outer))
                if (engine::Name(outer).find(source.inside) != std::string::npos)
                    return true;
            return false;
        }

        std::vector<ue::UObject*> Objects(const Source& source)
        {
            auto objects = game::Assets(source.className);
            std::erase_if(objects, [&source](ue::UObject* object) { return !Matches(source, object); });
            return objects;
        }
    }

    Held::Held(std::vector<Source> from) : sources(std::move(from))
    {
    }

    void Held::Keep(const std::function<double(double)>& change)
    {
        for (const auto& source : sources)
            for (const auto object : Objects(source))
            {
                const auto numbers = reflect::Numbers(object, source.property);
                if (numbers.empty() && !missing && !reflect::Offset(source.className, source.property))
                    missing = true;
                for (const auto& number : numbers)
                {
                    const double now = number.Get();
                    const auto [it, added] = cells.try_emplace(number.at);
                    auto& cell = it->second;
                    // Memory that was freed and used again belongs to another object.
                    if (added || cell.owner.object != object || now != cell.written)
                    {
                        cell.owner = engine::MakeWeak(object);
                        cell.original = now;
                    }
                    const double wanted = change(cell.original);
                    if (wanted != now)
                    {
                        number.Set(wanted);
                        if (added && logged.insert(source.property).second)
                            log::Info("{}.{} {} held at {}", source.className, source.property, cell.original, number.Get());
                    }
                    cell.written = number.Get();
                }
            }
    }

    void Held::Drop()
    {
        int restored = 0;
        for (const auto& source : sources)
            for (const auto object : Objects(source))
                for (const auto& number : reflect::Numbers(object, source.property))
                {
                    const auto it = cells.find(number.at);
                    if (it == cells.end() || it->second.owner.Get() != object || number.Get() != it->second.written)
                        continue;
                    number.Set(it->second.original);
                    ++restored;
                }
        cells.clear();
        logged.clear();
        if (restored)
            log::Info("{}.{} and the rest put back, {} value(s)", sources.front().className, sources.front().property, restored);
    }

    bool Held::Missing() const
    {
        return missing;
    }
}
