#pragma once

#include <cstdint>

#include "xt/unreal/ue.h"
#include "tadm.h"

namespace tadm
{
    class Feature;
}

// Remembers what a game field held before a feature changed it, so turning the feature off puts that back.
// When the game writes the field itself while the feature holds it, the game's new value becomes the one to
// put back. Keyed by object and field, so a new pawn after a load gets its own original. Game thread only.
namespace tadm::track
{
    // Copies the value the field goes back to into `out`. False when the field can't be tracked.
    bool Original(const Feature* feature, ue::UObject* object, int32_t offset, void* out, size_t size);
    void Write(const Feature* feature, ue::UObject* object, int32_t offset, const void* value, size_t size);

    // Writes back every original this feature changed on objects that still exist, then forgets them. A field
    // another feature still holds is left to that one.
    void Restore(const Feature* feature);
    // Forgets fields whose object is gone.
    void Prune();

    template <class T>
    T Original(const Feature* feature, ue::UObject* object, int32_t offset)
    {
        T value{};
        Original(feature, object, offset, &value, sizeof(T));
        return value;
    }

    template <class T>
    void Write(const Feature* feature, ue::UObject* object, int32_t offset, T value)
    {
        Write(feature, object, offset, &value, sizeof(T));
    }
}
