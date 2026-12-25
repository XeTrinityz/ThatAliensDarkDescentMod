#pragma once

#include <string>
#include <string_view>

#include "xt/unreal/ue.h"
#include "tadm.h"

// What the game's data assets call themselves. Game thread only. Every text is read once and kept, since reading one leaves
// a string behind.
namespace tadm::assets
{
    // A text property as plain UTF-8. The game's markup is taken out, and the numbers it fills in come from the asset.
    std::string Text(ue::UObject* asset, std::string_view className, std::string_view property);

    // A class or asset name as words, like Drone for BP_Alien_Drone_C.
    std::string Words(std::string name);
}
