#pragma once

#include <functional>
#include <initializer_list>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "xt/unreal/engine.h"
#include "xt/unreal/ue.h"
#include "tadm.h"

// Numbers the game reads live from its config assets, held at something else while a row is on. The assets are shared
// and never saved, so nothing here reaches a save.
namespace tadm::tuning
{
    // Where a number lives. A property that's a map, an array or a struct counts for every number in it.
    struct Source
    {
        std::string className;
        std::string property;
        // When set, only objects inside one with this in its name, like the outputs of a mining job.
        std::string inside = {};
    };

    class Held
    {
    public:
        explicit Held(std::vector<Source> sources);

        // Game thread, each tick. `change` makes the held value from the game's own.
        void Keep(const std::function<double(double)>& change);
        // Game thread. Puts back every number that still holds what Keep wrote.
        void Drop();
        // True once a source's class is there but has no such property, so its row can lock.
        bool Missing() const;

    private:
        struct Cell
        {
            engine::Weak owner;
            double original = 0;
            double written = 0;
        };
        std::vector<Source> sources;
        std::map<uint8_t*, Cell> cells;
        // Properties the log already has a line for, since some have a value on hundreds of objects.
        std::set<std::string> logged;
        bool missing = false;
    };
}
