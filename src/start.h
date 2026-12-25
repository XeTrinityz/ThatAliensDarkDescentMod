#pragma once

namespace xt
{
    class Feature;
}

// The mod's part of start, stop and each tick. The kit does the rest.
namespace tadm::start
{
    // On the kit's start thread once the menu is up. The menu doesn't need the engine, so when a patch breaks the scans
    // it still opens and the rows that need the game lock.
    void Start();
    // At unload, after every feature is put back.
    void Stop();

    // Game thread, each tick before the features.
    void Refresh(bool wanted);
    // Game thread, after a feature's own restore. Puts back the fields the tracker held for it.
    void Stopped(const xt::Feature* feature);
    // Game thread, about once a second. Forgets tracked fields whose object is gone.
    void Second();
}
