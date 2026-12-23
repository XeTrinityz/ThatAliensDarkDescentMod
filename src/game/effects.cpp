#include "game/effects.h"

#include <algorithm>

#include "game/game.h"
#include "xt/core/log.h"

namespace tadm::effects
{
    namespace
    {
        // Tinda_EffectPlugin.Modifier.
        struct Modifier
        {
            uint8_t op = 0;
            uint8_t pad0[7]{};
            uint8_t assetHoldingValue[0x28]{};
            ue::FName propertyHoldingValue{};
            float value = 0;
            ue::FName attribute{};
            uint8_t pad1[4]{};
            uint8_t query[0x50]{};
        };
        static_assert(offsetof(Modifier, propertyHoldingValue) == 0x30 && offsetof(Modifier, attribute) == 0x3C);
        static_assert(offsetof(Modifier, query) == 0x48 && sizeof(Modifier) == 0x98);

        bool CallNamed(ue::UObject* handler, std::string_view name, std::string_view function, ue::UObject** found)
        {
            const auto key = game::Tag(name);
            if (!handler || !key)
                return false;
            const auto fill = [&key](game::Params& params) { return params.Set("_Name", *key); };
            if (found)
            {
                *found = game::Return<ue::UObject*>(handler, function, fill).value_or(nullptr);
                return *found != nullptr;
            }
            return game::Return<bool>(handler, function, fill).value_or(false);
        }
    }

    ue::UObject* HandlerOf(ue::UObject* actor)
    {
        return game::Part(actor, "EffectHandlerComponent");
    }

    bool Has(ue::UObject* actor, std::string_view name)
    {
        return CallNamed(HandlerOf(actor), name, "HasEffectWithName", nullptr);
    }

    bool HasTag(ue::UObject* actor, std::string_view tag)
    {
        const auto handler = HandlerOf(actor);
        const auto key = game::Tag(tag);
        return handler && key &&
            game::Return<bool>(handler, "HasEffectWithTagExact", [&key](game::Params& params) {
                return params.Set("GameplayTag", *key) && params.Set("_ConsiderOnlyActivated", true);
            }).value_or(false);
    }

    ue::UObject* Apply(ue::UObject* actor, const Recipe& recipe)
    {
        const auto maker = game::Defaults("Tinda_Effect");
        const auto name = game::Tag(recipe.name);
        if (!actor || !maker || !name)
            return nullptr;

        std::vector<ue::FName> tags;
        for (const auto& tag : recipe.tags)
            if (const auto key = game::Tag(tag))
                tags.push_back(*key);

        std::vector<Modifier> changes(recipe.changes.size());
        for (size_t i = 0; i < changes.size(); ++i)
        {
            const auto stat = game::Tag(recipe.changes[i].stat);
            if (!stat)
                return nullptr;
            changes[i].op = static_cast<uint8_t>(recipe.changes[i].op);
            changes[i].value = recipe.changes[i].value;
            changes[i].attribute = *stat;
        }

        // The game copies both arrays, so these only have to live through the call.
        const auto effect = game::Return<ue::UObject*>(maker, "FastCreateAndTryApplyEffect", [&](game::Params& params) {
            const auto count = static_cast<int32_t>(tags.size());
            const auto changed = static_cast<int32_t>(recipe.changes.size());
            return params.Set("_Source", actor) && params.Set("_Target", actor) && params.Set("_Name", *name) &&
                params.Set("_EffectsTagToApply", ue::TArray<ue::FName>{tags.data(), count, count}) &&
                params.Set("_Modifiers", ue::TArray<Modifier>{changes.data(), changed, changed}) &&
                params.Set("_bNeedToBeSaved", false) && params.Set("_StackingPolicy", uint8_t{1}) && params.Set("_Duration", -1.0f);
        }).value_or(nullptr);
        if (!effect)
            log::Warn("effects: the game refused {}", recipe.name);
        return effect;
    }

    void End(ue::UObject* actor, std::string_view name)
    {
        const auto handler = HandlerOf(actor);
        ue::UObject* effect = nullptr;
        for (int i = 0; i < 16 && CallNamed(handler, name, "GetEffectWithName", &effect); ++i)
            game::Call(effect, "EndEffect");
    }

    void Held::Keep(const std::vector<ue::UObject*>& actors, const Recipe& recipe)
    {
        if (!(recipe == current))
        {
            Drop();
            current = recipe;
        }
        std::erase_if(carriers, [&](const engine::Weak& carrier) {
            const auto actor = carrier.Get();
            if (actor && std::ranges::find(actors, actor) != actors.end())
                return false;
            if (actor)
                End(actor, current.name);
            return true;
        });
        for (const auto actor : actors)
        {
            if (Has(actor, recipe.name))
            {
                if (std::ranges::none_of(carriers, [actor](const engine::Weak& carrier) { return carrier.Get() == actor; }))
                    carriers.push_back(engine::MakeWeak(actor));
                continue;
            }
            if (Apply(actor, recipe) && std::ranges::none_of(carriers, [actor](const engine::Weak& carrier) { return carrier.Get() == actor; }))
                carriers.push_back(engine::MakeWeak(actor));
        }
    }

    void Held::Drop()
    {
        for (const auto& carrier : carriers)
            if (const auto actor = carrier.Get())
                End(actor, current.name);
        carriers.clear();
        current = {};
    }
}
