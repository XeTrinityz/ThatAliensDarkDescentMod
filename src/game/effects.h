#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "xt/unreal/engine.h"
#include "xt/unreal/ue.h"
#include "tadm.h"

// The game's own effects. Perks, wounds, drugs and stress all work through them: an effect sits on a marine, the squad, an
// enemy or the event system, puts states on it as tags and changes its numbers. Ending one puts everything back. Ours are
// made with the flag that keeps an effect out of saves. Game thread only.
namespace tadm::effects
{
    enum class Op : uint8_t
    {
        Add,
        Multiply,
        Set,
        SetBase,
    };

    struct Change
    {
        std::string stat;
        Op op = Op::Multiply;
        float value = 1;

        bool operator==(const Change&) const = default;
    };

    struct Recipe
    {
        // Ours alone, since ending an effect finds it by this name.
        std::string name;
        std::vector<std::string> tags;
        std::vector<Change> changes;

        bool operator==(const Recipe&) const = default;
    };

    // The part of an actor that carries its effects. Null when it has none.
    ue::UObject* HandlerOf(ue::UObject* actor);

    bool Has(ue::UObject* actor, std::string_view name);
    bool HasTag(ue::UObject* actor, std::string_view tag);
    // The new effect, or null when the game refused it.
    ue::UObject* Apply(ue::UObject* actor, const Recipe& recipe);
    // Ends every effect with this name on the actor.
    void End(ue::UObject* actor, std::string_view name);

    // One recipe held on a set of actors that comes and goes.
    class Held
    {
    public:
        // Gives it to actors that lack it, ends it on those no longer in the set and swaps it when the recipe changed.
        void Keep(const std::vector<ue::UObject*>& actors, const Recipe& recipe);
        void Drop();
        bool Any() const { return !carriers.empty(); }

    private:
        Recipe current;
        std::vector<engine::Weak> carriers;
    };
}
