#pragma once

#include <functional>

#include "core/ue.h"
#include "tadm.h"

namespace tadm::gamethread
{
    // Hooks ProcessEvent. From then on the kit's ticks and its job queue run on the game thread, from the outermost
    // ProcessEvent call.
    bool Init();
    // Runs `job` on the game thread at the next tick. False when the ProcessEvent hook isn't in, so callers can lock
    // what needs the game thread.
    bool Post(std::function<void()> job);

    // At unload. Nothing is posted after it.
    void Shutdown();

    bool IsGameThread();

    // Game thread. Runs `before` right before the game calls this function. One function at a time.
    void Watch(ue::UFunction* function, void (*before)());

    // Calls the game's own ProcessEvent, past our hook. Game thread only.
    void ProcessEvent(ue::UObject* object, ue::UFunction* function, void* params);

    // True while jobs can be posted.
    bool Running();
}
