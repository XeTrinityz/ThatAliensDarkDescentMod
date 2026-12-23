#pragma once

#include <cstdint>
#include <string_view>

#include "tadm.h"

// The game's own console variables, reached without the console.
namespace tadm::cvar
{
    // Shipping builds won't let the console set the ones registered as cheats, so this finds where the game keeps
    // an int variable's value instead. The value as the game thread and the render thread see it, in that order.
    // Null when the code that registers the variable doesn't look as expected. The search runs once per name.
    int32_t* Int(std::wstring_view name);

    // An engine console variable, through the engine's own console manager.
    struct Variable;

    // Null when there's no such variable or the console manager wasn't found. Cached per name. Game thread.
    Variable* Find(std::wstring_view name);
    // Ints come back as floats too.
    float Get(Variable* variable);
    // Sets it at the priority it already has. The console's own priority would win over the game's graphics
    // settings until a restart, so they couldn't change it again.
    void Set(Variable* variable, float value);
}
